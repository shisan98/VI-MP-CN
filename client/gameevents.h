// gameEventTriggered, the decisions that need no game (gameevents_test.cpp checks them; the game side is
// gameeventsync.h). FiveM raises that event from GTA V's network events; here it is made from what VI:MP knows:
//
// - our own ped's losses (`OwnLosses`): the HURTs the server gave us, and any other drop of its health;
// - the people this game runs (`PersonLosses`): their health, looked at a few times a second;
// - the other players and the people of other games: the server's DAMAGE blob (`readDamage`);
// - getting into a vehicle (`Seats`).
//
// What this game cannot know is said as FiveM says "nothing" (attacker -1, weapon 0), never guessed.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace gevents {

// proto/src/blob.rs
constexpr uint8_t KIND_HELLO_DAMAGE = 84, KIND_DAMAGE = 85;
constexpr uint8_t DAMAGE_FATAL = 1 << 0;

// A HURT whose loss does not show (the armour took it, or the game has not applied it yet) is told after this long.
constexpr uint64_t kHurtWaitMs = 300;
// A death this soon after a HURT is that HURT's (our health can be set a moment after it: combat.h HurtCheck).
constexpr uint64_t kLateDeathMs = 1000;
constexpr size_t kMaxHurts = 64;
// Once the game's record names us, a later loss under this is the wound bleeding, not a new hit.
constexpr int kMinDrop = 2;

struct Damage {
    uint16_t victim = 0, attacker = 0;  // network ids; attacker 0: nobody known
    uint16_t damage = 0;
    bool fatal = false;
    uint32_t weapon = 0;
};
// u16 victim, u16 attacker, u16 damage, u8 flags, u64 weapon.
inline bool readDamage(const std::vector<uint8_t>& b, Damage& d) {
    if (b.size() < 15) return false;
    uint64_t weapon;
    std::memcpy(&d.victim, b.data(), 2);
    std::memcpy(&d.attacker, b.data() + 2, 2);
    std::memcpy(&d.damage, b.data() + 4, 2);
    d.fatal = (b[6] & DAMAGE_FATAL) != 0;
    std::memcpy(&weapon, b.data() + 7, 8);
    d.weapon = static_cast<uint32_t>(weapon);
    return d.victim != 0;
}

// A loss to tell scripts of. attacker 0: not one of the server's HURTs.
struct Loss {
    uint16_t attacker = 0;
    uint32_t weapon = 0;
    int damage = 0;
    bool fatal = false;
};

// Our own ped.
class OwnLosses {
public:
    void hurt(uint16_t attacker, uint32_t weapon, int damage, uint64_t now) {
        if (hurts_.size() < kMaxHurts) hurts_.push_back({{attacker, weapon, damage, false}, now});
    }
    void reset() { *this = OwnLosses{}; }

    // One frame. `ped` names our ped: a new one starts over.
    std::vector<Loss> update(std::pair<uint64_t, uint64_t> ped, int health, bool dead, uint64_t now) {
        std::vector<Loss> out;
        if (!known_ || ped != ped_) {
            known_ = true;
            ped_ = ped;
            health_ = health;
            dead_ = dead;
            hurts_.clear();
            haveLast_ = false;
            return out;
        }
        const int drop = dead_ ? 0 : std::max(0, health_ - health);
        const bool died = dead && !dead_;
        if (dead_) hurts_.clear();
        if (!hurts_.empty() && (drop > 0 || died || now - hurts_.front().at >= kHurtWaitMs)) {
            for (const Hurt& h : hurts_) out.push_back(h.loss);
            out.back().fatal = died;
            last_ = hurts_.back();
            haveLast_ = true;
            hurts_.clear();
        } else if (hurts_.empty() && (drop > 0 || died)) {
            Loss l;
            l.damage = drop;
            l.fatal = died;
            if (died && haveLast_ && now - last_.at <= kLateDeathMs) l.attacker = last_.loss.attacker, l.weapon = last_.loss.weapon;
            out.push_back(l);
        }
        if (died) haveLast_ = false;
        health_ = health;
        dead_ = dead;
        return out;
    }

private:
    struct Hurt {
        Loss loss;
        uint64_t at = 0;
    };
    std::deque<Hurt> hurts_;
    Hurt last_;
    bool haveLast_ = false, known_ = false, dead_ = false;
    int health_ = 0;
    std::pair<uint64_t, uint64_t> ped_{};
};

// The people this game runs, each by its reference.
class PersonLosses {
public:
    using Key = std::pair<uint64_t, uint64_t>;
    struct Seen {
        int damage = 0;
        bool changed = false, died = false;
        Loss hurt;            // the last HURT another player gave it since the last look
        bool byPlayer = false;  // ... there was one
    };
    void reset() { people_.clear(); }
    void hurt(Key k, uint16_t attacker, uint32_t weapon, int damage) {
        auto f = people_.find(k);
        if (f == people_.end()) return;
        f->second.byPlayer = true;
        f->second.hurt = {attacker, weapon, damage, false};
    }
    void begin() {
        for (auto& [k, p] : people_) p.here = false;
    }
    Seen look(Key k, int health, bool dead) {
        Seen s;
        auto [f, fresh] = people_.try_emplace(k);
        Person& p = f->second;
        if (!fresh) {
            s.damage = p.dead ? 0 : std::max(0, p.health - health);
            s.died = dead && !p.dead;
            s.changed = s.damage > 0 || s.died;
            s.byPlayer = p.byPlayer && !p.dead;
            s.hurt = p.hurt;
        }
        p.byPlayer = false;
        p.health = health;
        p.dead = dead;
        p.here = true;
        return s;
    }
    // Whether we did it: the game's record names us (`recorded`), always. It stays for good, so after the first time
    // only with something we did lately (`lately`: a shot, a blow or a car) and for a loss of kMinDrop or more: a wound
    // bleeds a point at a time (dying of it just after our hit is ours). A shot that only passed by is never ours.
    bool ours(Key k, bool recorded, bool lately, int damage, bool died) {
        auto f = people_.find(k);
        if (f == people_.end()) return false;
        const bool was = f->second.recorded;
        f->second.recorded = recorded;
        return recorded && (!was || (lately && (died || damage >= kMinDrop)));
    }
    void end() {
        for (auto it = people_.begin(); it != people_.end();) it = it->second.here ? std::next(it) : people_.erase(it);
    }
    size_t size() const { return people_.size(); }

private:
    struct Person {
        int health = 0;
        bool dead = false, here = true, recorded = false, byPlayer = false;
        Loss hurt;
    };
    std::map<Key, Person> people_;
};

// Who sits in what, by network id: true when `player` is in a vehicle it was not in at the last look. The first look
// at a player only notes it: someone who comes into view driving did not get in now.
class Seats {
public:
    using Key = std::pair<uint64_t, uint64_t>;
    void reset() { in_.clear(); }
    void forget(uint16_t player) { in_.erase(player); }
    bool entered(uint16_t player, Key vehicle) {
        auto [f, fresh] = in_.try_emplace(player, vehicle);
        const bool yes = !fresh && f->second != vehicle && vehicle != Key{};
        f->second = vehicle;
        return yes;
    }

private:
    std::map<uint16_t, Key> in_;
};

// CEventNetworkEntityDamage's arguments as FiveM gives them since GTA V's build 2189, and a 14th of VI:MP's own, the
// damage in health points. 0 where GTA VI does not tell.
inline std::vector<int64_t> damageArgs(int64_t victim, int64_t attacker, const Loss& l, bool melee) {
    std::vector<int64_t> a(14, 0);
    a[0] = victim;
    a[1] = attacker ? attacker : -1;
    a[5] = l.fatal ? 1 : 0;
    a[6] = static_cast<int32_t>(l.weapon);  // signed, as GetHashKey gives it
    a[11] = melee ? 1 : 0;
    a[13] = l.damage;
    return a;
}

// The packed arguments of gameEventTriggered: (name, {args...}).
inline std::string pack(const std::string& name, const std::vector<int64_t>& args) {
    std::string o = "\x92";
    const auto put = [&o](uint64_t v, int bytes) {
        for (int i = bytes - 1; i >= 0; --i) o.push_back(static_cast<char>((v >> (8 * i)) & 0xFF));
    };
    o.push_back('\xda');
    put(name.size(), 2);
    o += name;
    o.push_back('\xdc');
    put(args.size(), 2);
    for (int64_t v : args) {
        o.push_back('\xd3');
        put(static_cast<uint64_t>(v), 8);
    }
    return o;
}

inline OwnLosses g_own;
inline PersonLosses g_people;

}  // namespace gevents
