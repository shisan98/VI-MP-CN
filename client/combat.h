// PvP in a game, the decisions that need no game (combat_test.exe checks them; the game side is combatsync.h).
//
// The shooter decides (FiveM's model, as ReVIved-MP and gecko-vimp use it): a copy of another player that loses
// health here to our shot, blow or car sends a HIT for its player to the server, which hands it to that player as a
// HURT; the copy's health is put back and follows what its player reports (NODE_HEALTH), so it only dies when its
// player does.
//
// Ported from gecko-vimp (https://github.com/Geckomacabre/vimp, commit c4a47fe), crates/vimp-client/src/combat.rs
// (`Blame`, `HealthTrack`, `line_passes`, `muzzle`, `shot_line`, the melee weapons and the time and distance limits,
// with their tests), GPL-3.0-or-later, Copyright (c) the vimp contributors; the limits there follow ReVIved-MP's
// note A79 (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182, client/src/game/dedicated.rs), GPL-3.0-or-later,
// Copyright (c) the ReVIvedMP contributors.
// Changed: written in C++; only player copies (peds) are tracked, not vehicles or other entities; the game is asked
// through `CopyView`; the HURT check (`HurtCheck`) is VI:MP's own.
//
// The "done by me" filter (`Config::byMe`, `kMinDrop`) follows the `Fight` function of
// elaaabozak's VI-MP (https://github.com/elaaabozak/VI-MP, commit 6a80b04, plugin/vimp_sync.cpp), GPL-3.0-or-later,
// Copyright (c) elaaabozak and the VI-MP contributors: a copy's drop counts only when the game's damage record names our
// ped (HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY) and it is at least 2 (the copy loses a point now and then on its own: falls,
// being placed; those added up to a kill). Changed: our shot's line still blames a drop in mode 1 (A79: the record
// misses many shots), the record naming our car counts too, and mode 0 keeps the rule from before. VI:MP's own: in mode
// 1 a drop on a copy in reach while we fight in melee (`meleeHit`) is ours as well, so punches
// the record misses still hurt.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace combat {

// A drop in a copy's health this soon after one of our shots, along that shot's line, is ours (A79: the game's own
// damage record misses many hits).
constexpr uint64_t kShotBlameMs = 1500;
// How near (m, from its centre) a shot's line must pass a copy for a drop on it to be ours, and how far it reaches.
constexpr float kShotNearM = 3.0f, kShotRangeM = 300.0f;
// A drop this soon after a car we drive passed this close, this fast, is ours (a ram or a run-over).
constexpr uint64_t kRamBlameMs = 1000;
constexpr float kRamRangeM = 6.0f, kRamMinSpeed = 2.0f;
// A copy this close to our ped on foot, fists or a melee weapon in hand, that loses health was hit by us.
constexpr float kMeleeReachM = 2.5f;
// A drop on a copy in reach this soon after we were in a melee fight (IS_PED_IN_MELEE_COMBAT) is our blow (melee_blame:
// the game's damage record, which damage_by_me asks for, does not name us for many punches).
constexpr uint64_t kMeleeBlameMs = 1000;
// Struck in a fight, the game has our ped strike back by itself, and the record names us for it: a player who had touched
// nothing took 8 health from who hit them (Staging, 2026-12-26). With our own moves read (Me::movesRead), a drop from our
// fists or melee weapon is ours only this soon after a blow we threw ourselves.
constexpr uint64_t kOwnBlowMs = 2000;
// Hits on one copy are summed this long before they go (one HIT, not one per pellet).
constexpr uint64_t kHitSumMs = 200;
// damage_by_me 1 or 2: a drop smaller than this is not ours (elaaabozak's VI-MP: the copy chips 1 point on its own).
constexpr int kMinDrop = 2;
// A copy whose health does not follow its player's is set again this often.
constexpr uint64_t kMirrorRetryMs = 500;

// Fists and melee weapons (the game's weapon hashes, as arm::normalize leaves them; 0: empty hands).
constexpr uint32_t kMeleeWeapons[] = {
    0,
    0x5595784F,  // unarmed, as this game reads it
    0xA2719263,  // unarmed
    0x29E48687,  // bat
    0xA856495A,  // bat (metal)
    0xE9578D10,  // brass knuckles
    0xD39BACD9,  // crowbar
    0x673FE88A,  // golf club
    0xDFD9E0BA,  // hammer
    0x6B992EEE,  // knife
    0x1F1A340C,  // knife (fillet)
    0x8D6185FC,  // knife (fixed blade)
    0x3DEF9F33,  // knife (switchblade)
    0x3BB4EDF6,  // lady hammer
    0xED6E6008,  // machete
    0xE107D85A,  // pipe wrench
    0x25DCBACC,  // pool cue
    0x44B3E022,  // spade
    0xF575FF13,  // switchblade
};
inline bool isMelee(uint32_t weapon) {
    for (uint32_t w : kMeleeWeapons)
        if (w == weapon) return true;
    return false;
}

// What a blow is told with: the melee weapon in hand, else fists (0 is a car's, which its player does not feel as a blow).
inline uint64_t blowWeapon(uint64_t inHand) {
    return inHand && isMelee(static_cast<uint32_t>(inHand)) ? inHand : 0xA2719263u;
}

inline float dist2(const float a[3], const float b[3]) {
    float d[3] = {a[0] - b[0], a[1] - b[1], a[2] - b[2]};
    return d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
}

// GTA's heading (radians, 0 north, counter-clockwise) from `from` toward `to`.
inline float headingTo(const float from[3], const float to[3]) { return std::atan2(-(to[0] - from[0]), to[1] - from[1]); }

// Where a shot starts: chest height, 0.8 m toward the target (not inside the ped).
inline void muzzle(const float pos[3], const float to[3], float out[3]) {
    float from[3] = {pos[0], pos[1], pos[2] + 0.5f};
    float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    float k = len < 0.01f ? 0.0f : 0.8f / len;
    for (int i = 0; i < 3; ++i) out[i] = from[i] + d[i] * k;
}

constexpr float kPersonShotM = 300.0f;

// Where another player's shot starts on their copy here (ReVIved-MP's A78, client/src/game/dedicated.rs): the gun hand,
// 0.5 m ahead toward the target, 0.2 m to the right, 0.45 m up from the copy's root; and the heading that faces it
// (0 to 2 pi, as SET_ENTITY_HEADING takes it in this build).
inline void gunHand(const float copy[3], const float at[3], float from[3], float& heading) {
    float d[2] = {at[0] - copy[0], at[1] - copy[1]};
    float len = std::max(1e-3f, std::sqrt(d[0] * d[0] + d[1] * d[1]));
    float fx = d[0] / len, fy = d[1] / len;
    from[0] = copy[0] + fx * 0.5f + fy * 0.2f;
    from[1] = copy[1] + fy * 0.5f - fx * 0.2f;
    from[2] = copy[2] + 0.45f;
    heading = std::atan2(-fx, fy);
    if (heading < 0) heading += 6.2831853f;
}

// Where a shot of one of the game's own people goes (npcsync.h): at whom they fight, chest high (`target` null: the game
// names nobody, or someone out of a shot's reach), else 40 m the way they face.
inline void personShotAt(const float from[3], float heading, const float* target, float at[3]) {
    if (target && dist2(from, target) <= kPersonShotM * kPersonShotM) {
        at[0] = target[0], at[1] = target[1], at[2] = target[2] + 0.3f;
        return;
    }
    at[0] = from[0] - std::sin(heading) * 40.0f;
    at[1] = from[1] + std::cos(heading) * 40.0f;
    at[2] = from[2] + 0.5f;
}

// Whether the line from `from` through `to` (on to kShotRangeM) passes within `within` of `at`.
inline bool linePasses(const float from[3], const float to[3], const float at[3], float within) {
    float d[3] = {to[0] - from[0], to[1] - from[1], to[2] - from[2]};
    float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 0.01f) return false;
    float u[3] = {d[0] / len, d[1] / len, d[2] / len};
    float v[3] = {at[0] - from[0], at[1] - from[1], at[2] - from[2]};
    float t = v[0] * u[0] + v[1] * u[1] + v[2] * u[2];
    if (t < -within || t > kShotRangeM) return false;
    float p[3] = {v[0] - u[0] * t, v[1] - u[1] * t, v[2] - u[2] * t};
    return p[0] * p[0] + p[1] * p[1] + p[2] * p[2] <= within * within;
}

// This frame's local player, as Blame::note takes it.
struct Me {
    bool ped = false;         // we have a ped
    float pos[3] = {};
    uint32_t weapon = 0;      // in hand (arm::normalize: 0 empty hands)
    bool inVehicle = false;
    bool shot = false;        // fired this frame: from `from` to `to`
    float from[3] = {}, to[3] = {};
    bool driving = false;     // at the wheel: the car's centre and speed
    float carPos[3] = {};
    float carSpeed = 0;
    bool melee = false;       // in a melee fight this frame (IS_PED_IN_MELEE_COMBAT)
    bool blow = false;        // throwing a blow this frame, whatever is in hand (a gun's butt, a kick)
    bool movesRead = false;   // `blow` can be told in this build (animsync.h, g_meleeMoves)
};

// What the local player did lately that can hurt a copy.
struct Blame {
    struct Shot { uint64_t t; float from[3], to[3]; };
    struct Trail { uint64_t t; float at[3]; };
    bool ped = false, inVehicle = false;
    float pos[3] = {};
    uint32_t weapon = 0;
    uint64_t meleeAt = 0;     // when we last fought on foot with fists or a melee weapon, or threw any blow (0: never)
    uint64_t blowAt = 0;      // when we last threw a blow ourselves (0: never)
    bool movesRead = false;
    std::deque<Shot> shots;
    std::deque<Trail> trail;

    void note(uint64_t now, const Me& me) {
        ped = me.ped;
        inVehicle = me.inVehicle;
        std::copy(me.pos, me.pos + 3, pos);
        weapon = me.weapon;
        if (me.ped && !me.inVehicle && (me.blow || (me.melee && isMelee(me.weapon)))) meleeAt = now ? now : 1;
        movesRead = me.movesRead;
        if (me.ped && me.blow) blowAt = now ? now : 1;
        if (me.shot) {
            Shot s{now, {}, {}};
            std::copy(me.from, me.from + 3, s.from);
            std::copy(me.to, me.to + 3, s.to);
            shots.push_back(s);
        }
        while (!shots.empty() && now - shots.front().t > kShotBlameMs) shots.pop_front();
        if (me.driving && me.carSpeed >= kRamMinSpeed) {
            Trail t{now, {}};
            std::copy(me.carPos, me.carPos + 3, t.at);
            trail.push_back(t);
        }
        while (!trail.empty() && now - trail.front().t > kRamBlameMs) trail.pop_front();
        while (trail.size() > 256) trail.pop_front();
        while (shots.size() > 256) shots.pop_front();
    }
    bool shotLately(uint64_t now) const { return !shots.empty() && now - shots.back().t <= kShotBlameMs; }
    // One of our shots of the last kShotBlameMs went at `at`.
    bool shotAt(const float at[3], uint64_t now) const {
        for (const Shot& s : shots)
            if (now - s.t <= kShotBlameMs && linePasses(s.from, s.to, at, kShotNearM)) return true;
        return false;
    }
    // Our ped, on foot, fists or a melee weapon in hand, is within reach of `at`.
    bool withinReach(const float at[3]) const {
        return isMelee(weapon) && inReach(at);
    }
    bool inReach(const float at[3]) const { return ped && !inVehicle && dist2(pos, at) <= kMeleeReachM * kMeleeReachM; }
    // We were in a melee fight, or threw a blow, within the last kMeleeBlameMs and `at` is within reach: a drop there is
    // our blow. With a gun in hand only a blow counts: every one of them (70 health each) was given back to the copy
    // and never told to its player.
    bool meleeHit(const float at[3], uint64_t now) const {
        return meleeAt && now >= meleeAt && now - meleeAt <= kMeleeBlameMs && inReach(at);
    }
    // On foot with fists or a melee weapon, and no blow thrown by us lately: what our ped did, it did by itself.
    bool threwNone(uint64_t now) const {
        return movesRead && ped && !inVehicle && isMelee(weapon) && !(blowAt && now >= blowAt && now - blowAt <= kOwnBlowMs);
    }
    // A car we drive passed within kRamRangeM of `at`, moving, in the last kRamBlameMs.
    bool rammed(const float at[3], uint64_t now) const {
        for (const Trail& t : trail)
            if (now - t.t <= kRamBlameMs && dist2(t.at, at) <= kRamRangeM * kRamRangeM) return true;
        return false;
    }
};

// What the game says of a copy's wounds (combatsync.h, readWound). `marked`: it takes no script orders. `out`: it is
// knocked out, and gets up by itself; the mark stays on it after that.
struct Wound {
    bool marked = false, out = false;
};
// The mark is taken off a copy whose player is alive and on their feet (`ownerHealth` 0: not known), not while it lies
// knocked out here.
inline bool endsWound(Wound w, int ownerHealth, bool ownerDead, bool ownerDown) {
    return w.marked && !w.out && ownerHealth > 0 && !ownerDead && !ownerDown;
}

// How hurt the game holds a ped (combatsync.h, readHurt): 0 not, 1 and 2 it limps, 3 and more it is down or dead.
inline bool limps(int hurt) { return hurt == 1 || hurt == 2; }
// A copy limps and its player, alive and on their feet, does not: blows only the copy took. Its health is put back, that is
// not. Ended a few times at most in a row: the game may have its own reason for it.
struct LimpEnd {
    static constexpr uint64_t kWaitMs = 1000, kEveryMs = 1000;
    static constexpr int kTries = 5;
    uint64_t since = 0, at = 0;
    int tries = 0;
    bool step(int hurt, bool playerLimps, int ownerHealth, bool ownerDead, bool ownerDown, uint64_t now) {
        if (!limps(hurt)) {
            since = 0;
            if (at && now - at >= 10 * kEveryMs) tries = 0;
            return false;
        }
        if (playerLimps || ownerHealth <= 0 || ownerDead || ownerDown) {
            since = 0;
            return false;
        }
        if (!since) since = now;
        if (now - since < kWaitMs || (at && now - at < kEveryMs) || tries >= kTries) return false;
        at = now;
        ++tries;
        return true;
    }
};

// Which life a hit was thrown at. HEALTH ends with the number of the life its player is in, one more each time they come
// back; a HIT ends with the one its copy was in, and the server passes that on at the end of the HURT. One of another life
// was on its way while its player died and came back: it is not taken. Older games and servers say none: then as before.
struct Lives {
    uint8_t life = 0;
    bool wasDead = false;
    // Our ped, looked at before each use: a hurt may come before the first HEALTH of the new life has gone out.
    uint8_t look(bool dead) {
        if (wasDead && !dead) ++life;
        wasDead = dead;
        return life;
    }
};
constexpr size_t kHealthLifeAt = 3, kHitLifeAt = 12;  // where it is in HEALTH, and in HIT and HURT
// The life a message says; -1: none.
inline int lifeSaid(const std::vector<uint8_t>& b, size_t at) { return b.size() > at ? b[at] : -1; }
// The most health its game gives that player, after the life in HEALTH (i16): what a full bar is. 0: not said.
constexpr size_t kHealthMaxAt = 4;
inline int maxSaid(const std::vector<uint8_t>& b) {
    return b.size() >= kHealthMaxAt + 2 ? static_cast<int16_t>(b[kHealthMaxAt] | b[kHealthMaxAt + 1] << 8) : 0;
}
inline void sayMax(std::vector<uint8_t>& b, int most) {
    if (b.size() != kHealthMaxAt) return;
    const int m = std::clamp(most, 0, 32767);
    b.push_back(static_cast<uint8_t>(m));
    b.push_back(static_cast<uint8_t>(m >> 8));
}
// How full a health bar is. Without the most said, the largest health seen of that player.
inline float fullness(int health, int most, int seen) {
    const int full = std::max({most > 0 ? most : seen, health, 1});
    return std::clamp(static_cast<float>(health) / static_cast<float>(full), 0.0f, 1.0f);
}
inline void sayLife(std::vector<uint8_t>& b, int life) {
    if (life >= 0) b.push_back(static_cast<uint8_t>(life));
}

// Whether the game may be asked who hurt a ped, by the parts it has. A ped with a health part and a flags part answers right
// without a damage part (measured 2026-12-24 on people a script made). Without this our copies were not asked (all 40 hits
// logged that night said "named us: no"). A simplified far ped has no flags part, and asking about it takes the game down.
inline bool recordReadable(bool damagePart, bool healthPart, bool flagsPart) { return damagePart || (healthPart && flagsPart); }

// What HealthTrack asks the game about one copy (combatsync.h; a stub in combat_test.cpp).
struct CopyView {
    virtual bool health(int& h) = 0;          // false: not known
    virtual bool dead() = 0;
    virtual bool damagedByMe() = 0;           // the game's damage record names our ped
    virtual bool damagedByMyCar() = 0;        // ... or the car we sit in
    virtual bool damagedByOther() = 0;        // ... or another player's copy (two of them fight each other here)
    virtual void clearDamage() = 0;
    virtual void setHealth(int h) = 0;        // may be refused (no health part): read it back
    virtual void kill() { setHealth(0); }     // its player died: also for a copy whose health may not be set
    virtual bool pos(float out[3]) = 0;
    virtual bool knockedOut() = 0;            // it lies knocked out (Wound::out)
    virtual bool goesDown() = 0;              // told to lie down as its player does, it does not lie yet
    virtual int maxHealth() = 0;
    virtual ~CopyView() = default;
};

constexpr int kKnockedOutHealth = 10;  // the game sets it on a ped it knocks out
// A blow that wounds or knocks out a copy is no amount: the game sets the copy's health to a level, which it does to the
// people of the street and not to a player. Told as the difference it was 109 to 140 of a player's 100 to 200, and one
// punch killed (Staging, 2026-12-26). It is told as a hard blow instead; the plain ones take 2 to 22.
constexpr int kHardBlow = 30;

struct Config {
    bool report = true;   // damage we do to a copy is sent (damage_sync and the server takes hits)
    bool mirror = true;   // a copy's health follows its player's
    bool death = false;   // death_sync: dead there, killed here; dead here while its player lives, remade
    uint64_t respawnMs = 1500;
    // After its player was seen dead and is alive again (a respawn), the dead copy is made again this soon.
    // It waited respawnMs too: the copy came back 1.5 s after its player, placed each frame meanwhile (12-12, 11:34).
    uint64_t respawnAfterDeathMs = 400;
    // copy_health_floor (with death_sync): while its player lives, a copy is kept at this much health at least. With
    // its player's own (say 24), one blow of ours killed it here first (it fell, lay 1.5 s and was made again, twice in
    // a fight on 12-12): its death comes from its player now. 0: its player's health, as before.
    int floor = 0;
    // damage_by_me: which drops are ours. 0: the game's damage record, our shot's line, a punch in reach or a car we
    // drove past (as before). 1: the record (our ped or our car) or our shot's line; a punch or a ram needs the record;
    // under kMinDrop never. 2: the record only, under kMinDrop never (elaaabozak's VI-MP).
    int byMe = 1;
    // melee_blame (mode 1): a drop on a copy in reach while we fight in melee is ours without the record, as a drop on
    // our shot's line is.
    bool meleeBlame = true;
    // A person of the street (npcsync.h): a wound or a knock-out is theirs to take, and is told whole.
    bool person = false;
};

// A copy in a wreck whose player lives: nothing may hurt it there, nor for a while after. It was shielded from the explosion
// once and burnt to death in its seat 4 s later, its player sliding on in the same jet (2026-12-26).
struct WreckShelter {
    static constexpr uint64_t kAfterMs = 2000;
    bool on = false;
    uint64_t seenAt = 0;
    // 1: shelter it now, -1: as it was again, 0: nothing changes.
    int step(bool inWreck, bool ownerDead, uint64_t now) {
        if (inWreck) seenAt = now;
        const bool want = !ownerDead && seenAt && now - seenAt < kAfterMs;
        if (want == on) return 0;
        on = want;
        if (!on) seenAt = 0;
        return on ? 1 : -1;
    }
};

// What became of a copy this frame.
struct Outcome {
    int damage = 0;          // >0: damage of ours to send its player (summed over kHitSumMs)
    bool byCar = false;      // a car did most of it (sent with no weapon)
    bool recorded = false;   // the game's damage record named us for some of it
    bool melee = false;      // a blow of ours in a melee fight did some of it (sent as fists when no weapon is in hand)
    std::string drops;       // the health its parts took it from and to, for the log ("164>124 130>54!": ! levelled)
    bool unheld = false;     // its player's health was set on it and did not hold
    bool killed = false;     // its player is dead: health 0 was set on it this frame
    bool stands = false;     // ... and has been for kStandsMs without it dying (said once per death)
    bool respawn = false;    // dead here kRespawnMs while its player lives: make it again
    bool nextLife = false;   // its player is in another life than at our last look
    // A drop the rule from before (damage_by_me=0) would have called ours, left out this frame by damage_by_me:
    int underMin = 0;        // under kMinDrop
    int notThrown = 0;       // our ped's own answer to a blow: we threw none (Blame::threwNone)
    int unconfirmed = 0;     // the game's damage record did not name us (nor, in mode 1, did our shot pass by it)
};

constexpr uint64_t kStandsMs = 1000;  // a dead player's copy still alive here after this long is told of

// A copy's health as we last left it, and its player's.
struct HealthTrack {
    bool haveExpected = false;
    int expected = 0;       // its health here after our last look (as read back)
    bool haveApplied = false;
    int applied = 0;        // its player's health last set here
    uint64_t retryAt = 0;
    uint32_t owed = 0, owedByCar = 0;
    bool owedRecorded = false, owing = false, owedMelee = false;
    uint64_t owedSince = 0;
    std::string drops;
    bool dying = false;     // dead here while its player lives, since deadSince
    uint64_t deadSince = 0;
    bool ownerWasDead = false;  // its player was seen dead: the next life is a respawn
    bool wasOut = false;        // it lay knocked out at our last look
    uint64_t killSince = 0;     // its player died: the first try at killing it, this death (ownerWasDead)
    bool standsSaid = false;
    uint64_t oursAt = 0;    // the last drop here that was ours (the game played its own reaction to it here)
    int life = -1;          // which life of its player's it is in (Lives; -1: not said)

    // Its copy can be made again now: a blow of ours not told yet would be forgotten with it.
    bool settled() const { return !owing; }

    // One frame: damage we did (see Blame) noted and put back; its player's health (`ownerHealth`, 0 unknown), death
    // (`ownerDead`) and life (`ownerLife`, -1 not said) followed.
    Outcome update(CopyView& g, const Config& cfg, const Blame& me, int ownerHealth, bool ownerDead, uint64_t now, int ownerLife = -1) {
        Outcome out;
        // What it lost before the news of another life, told or not, was done to the one before. Told now it would name this.
        out.nextLife = life >= 0 && ownerLife >= 0 && ownerLife != life;
        if (ownerLife >= 0) life = ownerLife;
        if (out.nextLife) {
            owed = owedByCar = 0;
            owedRecorded = owing = owedMelee = haveExpected = false;
            g.clearDamage();
        }
        int here = 0;
        bool haveHere = g.health(here);
        // A ped knocked out has its health set to half of its most when it wakes (game+0x2B82940): no hit. Ours was put
        // back to more before that, so it read as 75 more of our blow (23-12).
        const bool isOut = g.knockedOut(), woke = wasOut && !isOut;
        wasOut = isOut;
        // A copy told to lie down as its player does is knocked out too: its health goes to 10, and it falls a frame or more
        // later. That is no blow of ours (in a fight its player was told a hit of 180 or 190), and put back before it lies,
        // the copy stayed on its feet (24 of 164 falls, 23-12).
        const bool falls = haveHere && here <= kKnockedOutHealth && g.goesDown();
        if (!falls && haveHere && haveExpected && here < expected) {
            bool byPed = me.ped && g.damagedByMe();
            bool byCar = me.inVehicle && g.damagedByMyCar();
            float at[3];
            bool haveAt = g.pos(at);
            bool shot = haveAt && me.shotAt(at, now);
            bool close = haveAt && me.withinReach(at);
            // Next to us in a brawl, a blow the record puts on another player's copy is that player's to report, not ours.
            bool blow = cfg.meleeBlame && haveAt && me.meleeHit(at, now) && (byPed || !g.damagedByOther());
            bool weapon = shot || byPed || close || blow;
            bool rammed = !weapon && (byCar || (haveAt && me.rammed(at, now)));
            if (woke) weapon = rammed = false;
            if (weapon && !shot && me.threwNone(now)) {
                if (cfg.report) out.notThrown += expected - here;
                weapon = false;
            }
            if (cfg.byMe > 0 && (weapon || rammed)) {
                // Only what the game says we did (and, in mode 1, our shots), never a point or so.
                bool sure = byPed || (cfg.byMe == 1 && (shot || blow));
                bool sureCar = !sure && byCar;
                if (expected - here < kMinDrop) {
                    if (cfg.report) out.underMin += expected - here;
                    weapon = rammed = false;
                } else if (!sure && !sureCar) {
                    if (cfg.report) out.unconfirmed += expected - here;
                    weapon = rammed = false;
                } else {
                    weapon = sure;
                    rammed = sureCar;
                }
            }
            if ((weapon || rammed) && cfg.report) {
                oursAt = now;
                uint32_t d = static_cast<uint32_t>(std::max(1, expected - here));
                // A blow that wounds or knocks out does not take an amount: the game sets the health to a third of its
                // most, or to 10. 0x003280C0 does it in two frames running: the second takes nothing more from a ped
                // whose health was not put back in between. One that kills (0: a takedown) is told whole.
                const bool levelled = blow && !(shot && !isMelee(me.weapon)) && here <= g.maxHealth() / 3 + 1;
                if (levelled && here > 0 && !cfg.person) d = std::min(d, static_cast<uint32_t>(kHardBlow));
                owed = levelled ? std::max(owed, d) : owed + d;
                if (drops.size() < 60) drops += (drops.empty() ? "" : " ") + std::to_string(expected) + ">" + std::to_string(here) + (levelled ? "!" : "");
                if (rammed) owedByCar += d;
                owedRecorded = owedRecorded || byPed || byCar;
                owedMelee = owedMelee || (weapon && ((blow && (!shot || isMelee(me.weapon))) || (close && !shot)));
                if (!owing) owedSince = now;
                owing = true;
            }
            g.clearDamage();
            // Put back while it lives here and there: its player's health comes in the stream.
            if (!ownerDead && !g.dead()) {
                g.setHealth(expected);
                // As it is now: a set the game refused leaves the drop, which is not counted again next frame.
                haveHere = g.health(here);
            }
        }
        if (owing && now - owedSince >= kHitSumMs) {
            out.damage = static_cast<int>(std::min<uint32_t>(std::max<uint32_t>(owed, 1), 0xFFFF));
            out.byCar = owedByCar * 2 > owed;
            out.recorded = owedRecorded;
            out.melee = owedMelee;
            out.drops = std::move(drops);
            drops.clear();
            owed = owedByCar = 0;
            owedRecorded = owing = owedMelee = false;
        }
        // Its player's health (alive only), set when it changes and again while this one differs; with death_sync, at
        // least copy_health_floor.
        int want = cfg.death && cfg.floor > ownerHealth ? cfg.floor : ownerHealth;
        if (cfg.mirror && ownerHealth > 0 && !ownerDead && haveHere && !falls && here != want &&
            (!haveApplied || applied != want || now >= retryAt) && !g.dead()) {
            haveApplied = true;
            applied = want;
            retryAt = now + kMirrorRetryMs;
            g.setHealth(want);
            int back = 0;
            haveHere = g.health(back);
            out.unheld = haveHere && back != want;
            // Never above what was set: a set that lands late must not make its player's own loss read as ours.
            here = std::min(back, want);
        }
        haveExpected = haveHere;
        expected = here;
        // Death follows its player: dead there, killed here (it falls and stays down); dead here (a car, an
        // explosion, a hit of ours its player lived through) while its player lives: made again after a while.
        if (!cfg.death) return out;
        bool deadHere = g.dead();
        if (ownerDead) {
            dying = false;
            if (!ownerWasDead) {
                killSince = now;
                standsSaid = false;
            }
            ownerWasDead = true;
            if (!deadHere) {
                if (!standsSaid && now - killSince >= kStandsMs) out.stands = standsSaid = true;
                g.kill();
                out.killed = true;
                int back = 0;
                haveExpected = g.health(back);
                expected = back;
            }
            haveApplied = false;
        } else if (deadHere) {
            if (!dying) {
                dying = true;
                deadSince = now;
            }
            if (now - deadSince >= (ownerWasDead ? cfg.respawnAfterDeathMs : cfg.respawnMs)) {
                out.respawn = true;
                *this = HealthTrack{};
            }
        } else {
            dying = false;
            ownerWasDead = false;
        }
        return out;
    }
};

// A blow felt pushes only a body on its feet. Ours, pushed by a hurt of 4 as it lay in a ragdoll, slid 2 m and lost 9 of
// health to the ground, which nobody had told (2026-12-23). One that is seated, climbs or swims is not moved by it either.
constexpr bool blowPushes(bool seated, bool ragdoll, bool climbing, bool swimming) {
    return !seated && !ragdoll && !climbing && !swimming;
}

// C5: a copy feels its player's hits. Its player's health (NODE_HEALTH) dropping by kReactMinDrop or more
// is played on the copy as a cry and a small push (combatsync.h), as a blow is played on our own ped. Not a
// drop we did here (the game already reacted to our bullet or blow on the copy), not twice within kReactGapMs (fire,
// drowning, a burst), and not its death (death_sync plays that).
constexpr int kReactMinDrop = 5;
constexpr uint64_t kReactGapMs = 1200;
constexpr uint64_t kReactOursMs = 2000;  // a drop of ours here comes back in its player's health within this
struct HitReact {
    int last = 0;      // its player's health last seen alive (0: not known)
    uint64_t at = 0;   // the last reaction
    // ownerHealth: 0 not known; oursAt: HealthTrack::oursAt. Returns the drop to react to, or 0.
    int update(int ownerHealth, bool ownerDead, uint64_t oursAt, uint64_t now) {
        int prev = last;
        last = ownerHealth > 0 && !ownerDead ? ownerHealth : 0;
        if (!prev || !last) return 0;
        int drop = prev - last;
        if (drop < kReactMinDrop) return 0;
        if (oursAt && now - oursAt < kReactOursMs) return 0;
        if (at && now - at < kReactGapMs) return 0;
        at = now;
        return drop;
    }
};

// Armour (C16). In this game armour is per body part (0 head, 1 torso, 2 and 3 the arms, 4 and 5 the legs; a part
// with no armour piece on it reads -1), worn as an outfit item. A HURT comes from the shooter's game, where our copy
// wears no armour, so it is the whole damage: our armour takes it first, the torso then the others, and only what is
// left reaches our health. `parts` is lowered by what each part took; the result is the damage left.
constexpr int kArmourParts = 6;
inline int absorb(float (&parts)[kArmourParts], int dmg) {
    static constexpr int kOrder[kArmourParts] = {1, 0, 2, 3, 4, 5};
    float left = static_cast<float>(std::max(0, dmg));
    for (int i : kOrder) {
        if (left <= 0.f) break;
        if (!(parts[i] > 0.f)) continue;  // no piece (-1) or a spent one (0)
        float take = std::min(parts[i], left);
        parts[i] -= take;
        left -= take;
    }
    return static_cast<int>(std::ceil(left - 0.001f));
}

// A HURT taken on our own ped: the damage given with the game's function, and checked a while later; if our health
// did not go down by at least half of it, it is set (ReVIved's way).
struct HurtCheck {
    static constexpr uint64_t kWaitMs = 300;
    bool waiting = false;
    int before = 0, amount = 0;
    uint64_t at = 0;
    // A HURT given now, our health `health` before it.
    void given(int health, int dmg, uint64_t now) {
        if (!waiting) {
            before = health;
            amount = 0;
            at = now;
        }
        waiting = true;
        amount += dmg;
    }
    // >= 0: set our health to this now (the damage did not take); -1: nothing to do. What that takes from us is added to
    // `real`: it is the server's, as the hurt was, and not a copy's blow to be given back (copyHitGuard).
    int due(int health, bool dead, uint64_t now, int& real) {
        if (!waiting || now - at < kWaitMs) return -1;
        waiting = false;
        if (dead || health <= before - (amount + 1) / 2) return -1;
        const int want = std::max(0, before - amount);
        real += health - want;
        return want;
    }
};

}  // namespace combat
