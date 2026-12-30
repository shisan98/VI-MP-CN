// combat_test: PvP decisions with no game (combat.h): whose damage a copy's drop is, putting it back, following its
// player's health, and our own HURTs. Ported from gecko-vimp's crates/vimp-client/src/combat.rs tests (see combat.h).
#include <cstdio>
#include <cstring>
#include <deque>
#include <initializer_list>
#include <vector>

#include "combat.h"

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}

constexpr uint32_t kPistol = 0x1B06D571, kUnarmed = 0x5595784F;

// A copy in a pretend game.
struct Stub : combat::CopyView {
    int hp = 200;
    bool byMe = false, byCar = false, byOther = false, refuseSet = false;
    float at[3] = {5, 0, 0};
    int sets = 0;
    bool health(int& h) override { h = hp; return true; }
    bool dead() override { return hp <= 0; }
    bool damagedByMe() override { return byMe; }
    bool damagedByMyCar() override { return byCar; }
    bool damagedByOther() override { return byOther; }
    void clearDamage() override { byMe = byCar = byOther = false; }
    void setHealth(int h) override {
        if (refuseSet) return;
        hp = h;
        ++sets;
    }
    bool pos(float out[3]) override {
        for (int i = 0; i < 3; ++i) out[i] = at[i];
        return true;
    }
    bool lies = false;
    int most = 200;
    bool knockedOut() override { return lies; }
    bool toldDown = false;
    bool goesDown() override { return toldDown; }
    int maxHealth() override { return most; }
    void hurt(int d, bool me = false, bool car = false) {
        hp -= d;
        byMe = byMe || me;
        byCar = byCar || car;
    }
};

combat::Me me(uint32_t weapon = kPistol, float x = 0) {
    combat::Me m;
    m.ped = true;
    m.pos[0] = x;
    m.weapon = weapon;
    return m;
}

combat::Me shotAt(float x, float y, float z) {
    combat::Me m = me();
    m.shot = true;
    float to[3] = {x, y, z};
    combat::muzzle(m.pos, to, m.from);
    for (int i = 0; i < 3; ++i) m.to[i] = to[i];
    return m;
}

void geometry() {
    float o[3] = {0, 0, 0}, north[3] = {0, 10, 0}, west[3] = {-10, 0, 0};
    check(std::fabs(combat::headingTo(o, north)) < 1e-6f, "north is heading 0");
    check(std::fabs(combat::headingTo(o, west) - 1.5707963f) < 1e-5f, "west is +90");
    float to[3] = {0, 10, 0.5f}, m[3];
    combat::muzzle(o, to, m);
    check(std::fabs(m[1] - 0.8f) < 1e-5f && std::fabs(m[2] - 0.5f) < 1e-5f, "the muzzle is chest high, 0.8 m toward the target");
    float a[3] = {0, 0, 0}, b[3] = {10, 0, 0}, ahead[3] = {25, 2, 0}, behind[3] = {-5, 0, 0};
    check(combat::linePasses(a, b, ahead, combat::kShotNearM), "a shot's line goes on past its point");
    check(!combat::linePasses(a, b, behind, combat::kShotNearM), "but not behind the shooter");
    check(combat::isMelee(0) && combat::isMelee(kUnarmed) && !combat::isMelee(kPistol), "fists are melee, a pistol is not");
    // A copy at the origin shooting north: its gun hand 0.5 m north, 0.2 m east (right), 0.45 m up; heading 0.
    float copy[3] = {0, 0, 1}, at1[3] = {0, 20, 1}, hand[3], h = -1;
    combat::gunHand(copy, at1, hand, h);
    check(std::fabs(hand[0] - 0.2f) < 1e-5f && std::fabs(hand[1] - 0.5f) < 1e-5f && std::fabs(hand[2] - 1.45f) < 1e-5f && std::fabs(h) < 1e-5f,
          "a copy's shot starts at its gun hand, and it faces the shot");
    float east[3] = {20, 0, 1};
    combat::gunHand(copy, east, hand, h);
    check(std::fabs(h - 4.712389f) < 1e-4f && std::fabs(hand[0] - 0.5f) < 1e-5f && std::fabs(hand[1] + 0.2f) < 1e-5f,
          "shooting east: heading 270 degrees (0 to 2 pi), the hand to the south");
}

void reportedAndFollowed() {
    Stub g;
    combat::Blame b;
    b.note(0, me());
    combat::Config cfg;
    combat::HealthTrack t;
    check(t.update(g, cfg, b, 200, false, 0).damage == 0, "a first look sends nothing");
    g.hurt(40, true);
    check(t.update(g, cfg, b, 200, false, 10).damage == 0, "a hit waits for the others of the same moment");
    check(g.hp == 200, "and the copy's health is put back");
    g.hurt(15, true);
    t.update(g, cfg, b, 200, false, 100);
    combat::Outcome o = t.update(g, cfg, b, 200, false, 10 + combat::kHitSumMs);
    check(o.damage == 55 && !o.byCar && o.recorded, "40 + 15 go as one hit of 55");
    // Someone else hurts it, and we did not fire: not ours, put back all the same.
    g.hurt(10);
    t.update(g, cfg, b, 200, false, 400);
    check(t.update(g, cfg, b, 200, false, 400 + combat::kHitSumMs).damage == 0, "a drop that is not ours is not sent");
    check(g.hp == 200, "and is put back too");
    t.update(g, cfg, b, 160, false, 1000);
    check(g.hp == 160, "its player's health is followed");
    combat::Config off;
    off.report = false;
    g.hurt(5, true);
    t.update(g, off, b, 160, false, 1100);
    check(t.update(g, off, b, 160, false, 1100 + combat::kHitSumMs).damage == 0, "with damage_sync off nothing is sent");
}

// copy_health_floor: a copy whose player is nearly dead is not killed here by one blow of ours; its blow still counts.
void floor() {
    combat::Blame b;
    b.ped = true;
    combat::Config cfg;
    cfg.death = true;
    cfg.floor = 100;
    Stub g;
    combat::HealthTrack t;
    t.update(g, cfg, b, 24, false, 0);
    check(g.hp == 100, "its player has 24: the copy is kept at 100");
    g.hurt(10, true);
    t.update(g, cfg, b, 24, false, 100);
    check(!g.dead() && g.hp == 100, "a blow of 10 does not kill it, and is put back");
    combat::Outcome o = t.update(g, cfg, b, 24, false, 100 + combat::kHitSumMs);
    check(o.damage == 10, "and is sent as ours");
    t.update(g, cfg, b, 120, false, 2000);
    check(g.hp == 120, "over the floor: its player's own");
    check(t.update(g, cfg, b, 0, true, 3000).killed && g.hp <= 0, "its player dies: killed here");
    // Off (0), or without death_sync: its player's health, as before.
    Stub h;
    combat::HealthTrack th;
    combat::Config off = cfg;
    off.floor = 0;
    th.update(h, off, b, 24, false, 0);
    check(h.hp == 24, "copy_health_floor=0: its player's 24");
    Stub k;
    combat::HealthTrack tk;
    combat::Config noDeath = cfg;
    noDeath.death = false;
    tk.update(k, noDeath, b, 24, false, 0);
    check(k.hp == 24, "death_sync=0: no floor (nothing would kill it)");
}

void deaths() {
    Stub g;
    combat::Blame b;
    combat::Config cfg;
    cfg.death = true;
    combat::HealthTrack t;
    t.update(g, cfg, b, 200, false, 0);
    combat::Outcome o = t.update(g, cfg, b, 0, true, 100);
    check(o.killed && g.hp <= 0, "its player dies: the copy is killed here");
    check(!t.update(g, cfg, b, 0, true, 5000).respawn && !t.update(g, cfg, b, 0, true, 5000).killed, "and stays down while its player is dead");
    check(!t.update(g, cfg, b, 200, false, 6000).respawn, "its player alive again: not at once");
    check(!t.update(g, cfg, b, 200, false, 6000 + cfg.respawnAfterDeathMs - 1).respawn, "nor before respawnAfterDeathMs");
    check(t.update(g, cfg, b, 200, false, 6000 + cfg.respawnAfterDeathMs).respawn, "but that long after its respawn: made again");
    check(cfg.respawnAfterDeathMs < cfg.respawnMs, "a respawn comes back sooner than a copy that died here alone");
    // Dead here from something else (a car, an explosion) while its player lives: made again too.
    Stub h;
    combat::HealthTrack th;
    th.update(h, cfg, b, 200, false, 0);
    h.hurt(500);
    th.update(h, cfg, b, 200, false, 100);
    check(h.hp <= 0, "a copy dead here is not brought back by setting its health");
    check(th.update(h, cfg, b, 200, false, 100 + cfg.respawnMs).respawn, "it is made again once its player is still alive");
    // A dead player's copy that the game will not kill (no health part): tried again each frame, never made again.
    Stub k;
    k.refuseSet = true;
    combat::HealthTrack tk;
    int tries = 0;
    bool remade = false;
    for (uint64_t ms = 0; ms < 3000; ms += 100) {
        combat::Outcome ok = tk.update(k, cfg, b, 0, true, ms);
        tries += ok.killed;
        remade = remade || ok.respawn;
    }
    check(tries == 30 && k.hp == 200 && !remade, "a kill that does not take is tried again; a dead player's copy is not made again");
    // ... and told of once per death, not every frame.
    auto stands = [&](combat::HealthTrack& tr, uint64_t from, uint64_t to) {
        int n = 0;
        for (uint64_t ms = from; ms < to; ms += 100) n += tr.update(k, cfg, b, 0, true, ms).stands;
        return n;
    };
    combat::HealthTrack ts;
    check(stands(ts, 10000, 10000 + combat::kStandsMs) == 0, "a copy still standing is not told of at once");
    check(stands(ts, 10000 + combat::kStandsMs, 13000) == 1, "but once after kStandsMs");
    ts.update(k, cfg, b, 200, false, 13000);
    check(stands(ts, 14000, 16000) == 1, "and again at its player's next death");
    // An unhurt copy has no health part: its health may not be set, and it dies with its player all the same.
    struct Bare : Stub {
        void kill() override { hp = 0; }
    } bare;
    bare.refuseSet = true;
    combat::HealthTrack tb;
    tb.update(bare, cfg, b, 164, false, 0);
    check(bare.hp == 200, "without a health part its player's health is not put on it");
    check(tb.update(bare, cfg, b, 0, true, 100).killed && bare.dead(), "but its player's death kills it");
    check(!tb.update(bare, cfg, b, 0, true, 5000).stands, "and it lies there");
    combat::Config off;
    combat::HealthTrack to;
    Stub d;
    to.update(d, off, b, 0, true, 0);
    check(d.hp == 200, "with death_sync off the copy is left alone");
}

void shotsBlame() {
    Stub g;
    combat::Blame b;
    b.note(0, me());
    combat::Config cfg;
    combat::HealthTrack t;
    t.update(g, cfg, b, 200, false, 0);
    // The game's damage record says nothing, but we fired at it.
    b.note(100, shotAt(5, 0, 0.5f));
    g.hurt(30);
    t.update(g, cfg, b, 200, false, 100 + combat::kShotBlameMs);
    check(t.update(g, cfg, b, 200, false, 100 + combat::kShotBlameMs + combat::kHitSumMs).damage == 30,
          "a drop soon after our shot at it is ours");
    g.hurt(30);
    uint64_t late = 200 + combat::kShotBlameMs + combat::kHitSumMs;
    t.update(g, cfg, b, 200, false, late);
    check(t.update(g, cfg, b, 200, false, late + combat::kHitSumMs).damage == 0, "long after the shot it is not");
    // A shot at something else, 8 m off the copy: an explosion there that hurts the copy is not ours.
    Stub g2;
    g2.at[0] = 20;
    g2.at[1] = 8;
    combat::HealthTrack t2;
    combat::Blame b2;
    t2.update(g2, cfg, b2, 200, false, 0);
    for (uint64_t ms : {100, 150, 200}) b2.note(ms, shotAt(20, 0, 0));
    g2.hurt(150);
    t2.update(g2, cfg, b2, 200, false, 250);
    check(t2.update(g2, cfg, b2, 200, false, 250 + combat::kHitSumMs).damage == 0, "a shot at something else hurts no copy");
}

void unheldOnce() {
    // A copy whose health the game will not set (no health part): its drop is sent once, not every frame; its
    // player's health is set again until it holds.
    Stub g;
    g.at[0] = 3;
    combat::Blame b;
    b.note(0, me());
    combat::Config cfg;
    cfg.byMe = 0;  // a ram the damage record does not name: the rule from before
    combat::HealthTrack t;
    t.update(g, cfg, b, 200, false, 0);
    g.refuseSet = true;
    g.hurt(70);
    int sent = 0;
    for (uint64_t ms = 100; ms < 2000; ms += 50) {
        combat::Me m = me();
        m.inVehicle = true;
        m.driving = true;
        m.carPos[0] = 2;
        m.carSpeed = 8;
        b.note(ms, m);
        sent += t.update(g, cfg, b, 200, false, ms).damage;
    }
    check(sent == 70, "a drop that cannot be put back is sent once");
    int changes = 0;
    for (uint64_t ms = 2000; ms < 4000; ms += 50) {
        if (ms == 3000) g.refuseSet = false;
        int before = g.hp;
        t.update(g, cfg, b, 160, false, ms);
        changes += before != g.hp;
    }
    check(g.hp == 160 && changes == 1, "its player's health is set again until it holds");
}

void ramsAndPunches() {
    Stub g;
    g.at[0] = 20;
    combat::Blame b;
    combat::Config cfg;
    cfg.byMe = 0;  // rams and punches the damage record does not name: the rule from before (byMeFilter has the rest)
    combat::HealthTrack t;
    t.update(g, cfg, b, 200, false, 0);
    struct At { uint64_t ms; float x; };
    for (At a : {At{0, 5.0f}, At{500, 12.0f}, At{1000, 16.0f}}) {
        uint64_t ms = a.ms;
        float x = a.x;
        combat::Me m = me(kPistol, x);
        m.inVehicle = m.driving = true;
        m.carPos[0] = x;
        m.carSpeed = 15;
        b.note(ms, m);
    }
    g.hurt(120);
    t.update(g, cfg, b, 200, false, 1300);
    combat::Outcome o = t.update(g, cfg, b, 200, false, 1300 + combat::kHitSumMs);
    check(o.damage == 120 && o.byCar && !o.recorded, "a car we drive past a copy is a ram");
    combat::Blame parked;
    combat::Me p = me();
    p.inVehicle = p.driving = true;
    p.carPos[0] = 19;
    p.carSpeed = 0.5f;
    parked.note(5000, p);
    float at[3] = {20, 0, 0}, far[3] = {40, 0, 0};
    check(!parked.rammed(at, 5000), "a parked car rams nobody");
    check(!b.rammed(at, 1000 + combat::kRamBlameMs + 1) && !b.rammed(far, 1000), "nor one long gone or far off");
    // A punch: no shot, and the record says nothing.
    Stub h;
    h.at[0] = 1.5f;
    combat::Blame fist;
    fist.note(0, me(0));
    combat::HealthTrack th;
    th.update(h, cfg, fist, 200, false, 0);
    h.hurt(25);
    th.update(h, cfg, fist, 200, false, 50);
    check(th.update(h, cfg, fist, 200, false, 50 + combat::kHitSumMs).damage == 25, "a punch on a copy in reach is ours");
    float near[3] = {1.5f, 0, 0};
    combat::Blame gun;
    gun.note(10, me(kPistol));
    combat::Blame away;
    away.note(10, me(kUnarmed, -5));
    check(!gun.withinReach(near) && !away.withinReach(near) && !combat::Blame().withinReach(near),
          "not with a gun in hand, from far, or with no ped");
}

// damage_by_me (elaaabozak's VI-MP): only drops the game's damage record puts on us (mode 1: or our shot's line), never
// under kMinDrop.
void byMeFilter() {
    check(combat::recordReadable(true, false, false) && combat::recordReadable(false, true, true), "a ped near us can be asked who hurt it");
    check(!combat::recordReadable(false, true, false) && !combat::recordReadable(false, false, true), "a simplified far one is never asked");
    // A copy next to us, fists in hand, that loses health on its own (no record, no shot).
    combat::Config one;  // the default, 1
    check(one.byMe == 1, "damage_by_me is 1 by default");
    {
        Stub g;
        g.at[0] = 1.5f;
        combat::Blame b;
        b.note(0, me(0));
        combat::HealthTrack t;
        t.update(g, one, b, 200, false, 0);
        g.hurt(25);
        combat::Outcome o = t.update(g, one, b, 200, false, 50);
        o.damage += t.update(g, one, b, 200, false, 50 + combat::kHitSumMs).damage;
        check(o.damage == 0 && o.unconfirmed == 25, "a drop in reach the record does not name is not sent (and is counted as left out)");
        check(g.hp == 200, "it is put back all the same");
        g.hurt(25, true);
        t.update(g, one, b, 200, false, 500);
        check(t.update(g, one, b, 200, false, 500 + combat::kHitSumMs).damage == 25, "a punch the record names is ours");
        g.hurt(1, true);
        combat::Outcome s = t.update(g, one, b, 200, false, 1000);
        s.damage += t.update(g, one, b, 200, false, 1000 + combat::kHitSumMs).damage;
        check(s.damage == 0 && s.underMin == 1 && g.hp == 200, "a drop of 1 is never ours, even named; it is put back");
        // A copy that chips 1 point many times: nothing adds up to a kill.
        int sent = 0;
        for (uint64_t ms = 2000; ms < 4000; ms += 100) {
            g.hurt(1, true);
            sent += t.update(g, one, b, 200, false, ms).damage;
        }
        check(sent == 0, "twenty drops of 1 send nothing");
    }
    {
        // Our shot passed by it, the record says nothing: ours in mode 1, not in mode 2.
        combat::Config two;
        two.byMe = 2;
        for (int mode : {1, 2}) {
            combat::Config cfg = mode == 1 ? one : two;
            Stub g;
            combat::Blame b;
            b.note(0, me());
            combat::HealthTrack t;
            t.update(g, cfg, b, 200, false, 0);
            b.note(100, shotAt(5, 0, 0.5f));
            g.hurt(30);
            t.update(g, cfg, b, 200, false, 150);
            int d = t.update(g, cfg, b, 200, false, 150 + combat::kHitSumMs).damage;
            check(mode == 1 ? d == 30 : d == 0, mode == 1 ? "mode 1: a drop on our shot's line is ours without the record"
                                                          : "mode 2: not without the record");
        }
        // A ram the record names (our car): ours, sent as a car's; one it does not name: not ours.
        Stub g;
        g.at[0] = 20;
        combat::Blame b;
        combat::Me m = me(kPistol, 18);
        m.inVehicle = m.driving = true;
        m.carPos[0] = 18;
        m.carSpeed = 12;
        b.note(0, m);
        combat::HealthTrack t;
        t.update(g, two, b, 200, false, 0);
        g.hurt(60, false, true);
        t.update(g, two, b, 200, false, 100);
        combat::Outcome o = t.update(g, two, b, 200, false, 100 + combat::kHitSumMs);
        check(o.damage == 60 && o.byCar && o.recorded, "a ram the record names is ours, by car");
        g.hurt(60);
        t.update(g, two, b, 200, false, 400);
        check(t.update(g, two, b, 200, false, 400 + combat::kHitSumMs).damage == 0, "one it does not name is not");
    }
}

// melee_blame: a punch the record misses is ours while we fight in melee, in reach, for kMeleeBlameMs.
void meleeFights() {
    auto fighting = [](uint32_t weapon, float x) {
        combat::Me m = me(weapon, x);
        m.melee = true;
        return m;
    };
    combat::Config cfg;  // damage_by_me=1, melee_blame on
    {
        Stub g;
        g.at[0] = 1.5f;
        combat::Blame b;
        b.note(0, fighting(0, 0));
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0);
        g.hurt(25);
        t.update(g, cfg, b, 200, false, 50);
        combat::Outcome o = t.update(g, cfg, b, 200, false, 50 + combat::kHitSumMs);
        check(o.damage == 25 && o.melee && !o.recorded, "a punch in a melee fight the record misses is ours, as a blow");
        check(g.hp == 200, "and the copy is put back");
        g.hurt(1);
        combat::Outcome s = t.update(g, cfg, b, 200, false, 600);
        s.damage += t.update(g, cfg, b, 200, false, 600 + combat::kHitSumMs).damage;
        check(s.damage == 0 && s.underMin == 1, "a drop of 1 is still not ours");
        g.hurt(25);
        uint64_t late = combat::kMeleeBlameMs + 500;
        combat::Outcome l = t.update(g, cfg, b, 200, false, late);
        l.damage += t.update(g, cfg, b, 200, false, late + combat::kHitSumMs).damage;
        check(l.damage == 0 && l.unconfirmed == 25, "a drop well after the fight is not ours");
    }
    {
        // Three in a brawl: another player's copy hits this one while we fight beside it.
        Stub g;
        g.at[0] = 1.5f;
        combat::Blame b;
        b.note(0, fighting(0, 0));
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0);
        g.hurt(25);
        g.byOther = true;
        combat::Outcome o = t.update(g, cfg, b, 200, false, 50);
        o.damage += t.update(g, cfg, b, 200, false, 50 + combat::kHitSumMs).damage;
        check(o.damage == 0 && o.unconfirmed == 25, "a blow the record puts on another copy is not ours");
        check(g.hp == 200, "and the copy is put back");
        g.hurt(25, true);
        g.byOther = true;
        o = t.update(g, cfg, b, 200, false, 400);
        o = t.update(g, cfg, b, 200, false, 400 + combat::kHitSumMs);
        check(o.damage == 25 && o.recorded, "one the record puts on us too is ours");
    }
    {
        // Struck, our ped strikes back by itself, and the record names us (Staging, 2026-12-26).
        Stub g;
        g.at[0] = 1.5f;
        combat::Me idle = fighting(0, 0);
        idle.movesRead = true;
        combat::Blame b;
        b.note(0, idle);
        combat::HealthTrack t;
        t.update(g, cfg, b, 130, false, 0);
        g.hurt(8, true);
        combat::Outcome o = t.update(g, cfg, b, 130, false, 50);
        const int left = o.notThrown;
        o = t.update(g, cfg, b, 130, false, 50 + combat::kHitSumMs);
        check(o.damage == 0 && left == 8, "an answer to a blow that we did not throw is not our hit");
        combat::Me mine = idle;
        mine.blow = true;
        b.note(1000, mine);
        b.note(1700, idle);
        g.hurt(8, true);
        o = t.update(g, cfg, b, 130, false, 1700);
        o = t.update(g, cfg, b, 130, false, 1700 + combat::kHitSumMs);
        check(o.damage == 8 && o.recorded, "the blow we threw is");
    }
    {
        combat::Config off = cfg;
        off.meleeBlame = false;
        Stub g;
        g.at[0] = 1.5f;
        combat::Blame b;
        b.note(0, fighting(0, 0));
        combat::HealthTrack t;
        t.update(g, off, b, 200, false, 0);
        g.hurt(25);
        combat::Outcome o = t.update(g, off, b, 200, false, 50);
        o.damage += t.update(g, off, b, 200, false, 50 + combat::kHitSumMs).damage;
        check(o.damage == 0 && o.unconfirmed == 25, "melee_blame=0: the record is needed, as before");
    }
    {
        Stub g;
        g.at[0] = 4.0f;  // out of reach
        combat::Blame b;
        b.note(0, fighting(0, 0));
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0);
        g.hurt(25);
        combat::Outcome o = t.update(g, cfg, b, 200, false, 50);
        o.damage += t.update(g, cfg, b, 200, false, 50 + combat::kHitSumMs).damage;
        check(o.damage == 0, "a copy out of reach is not our blow");
        combat::Blame gun;
        gun.note(0, fighting(kPistol, 0));
        float near[3] = {1.5f, 0, 0};
        check(!gun.meleeHit(near, 10), "nor with a gun in hand and no blow");
        // With a gun drawn our ped strikes with its butt or its feet: the blow says so.
        combat::Me butt = fighting(kPistol, 0);
        butt.blow = true;
        gun.note(20, butt);
        check(gun.meleeHit(near, 30) && !gun.meleeHit(near, 21 + combat::kMeleeBlameMs), "a blow with a gun in hand is ours, for as long");
        Stub hit;
        hit.at[0] = 1.5f;
        combat::HealthTrack h;
        h.update(hit, cfg, gun, 200, false, 30);
        hit.hurt(70);
        h.update(hit, cfg, gun, 200, false, 40);
        o = h.update(hit, cfg, gun, 200, false, 40 + combat::kHitSumMs);
        check(o.damage == 70 && o.melee, "and is told as a blow, not as a shot");
        check(combat::blowWeapon(0) == 0xA2719263u && combat::blowWeapon(kPistol) == 0xA2719263u && combat::blowWeapon(0x6B992EEE) == 0x6B992EEE,
              "with fists or the melee weapon in hand, never 0 nor a gun");
        butt.shot = true;
        butt.to[0] = 5.0f;
        gun.note(400, butt);
        hit.hurt(30);
        h.update(hit, cfg, gun, 200, false, 410);
        o = h.update(hit, cfg, gun, 200, false, 410 + combat::kHitSumMs);
        check(o.damage == 30 && !o.melee, "a shot in the middle of it stays a shot");
        combat::Blame car;
        combat::Me m = fighting(0, 0);
        m.inVehicle = true;
        car.note(0, m);
        check(!car.meleeHit(near, 10), "nor from a car");
    }
    {
        // Mode 2 (the record only) never takes the fight's word.
        combat::Config two = cfg;
        two.byMe = 2;
        Stub g;
        g.at[0] = 1.5f;
        combat::Blame b;
        b.note(0, fighting(0, 0));
        combat::HealthTrack t;
        t.update(g, two, b, 200, false, 0);
        g.hurt(25);
        combat::Outcome o = t.update(g, two, b, 200, false, 50);
        o.damage += t.update(g, two, b, 200, false, 50 + combat::kHitSumMs).damage;
        check(o.damage == 0, "damage_by_me=2: the record only");
    }
}

// A copy is to be made again (it plays no moves any more) `after` ms after a blow of ours landed on it: the blow is told
// first, and it waits no longer than that takes.
void madeAgain() {
    combat::Config cfg;
    int lost = 0, slow = 0;
    for (uint64_t after = 0; after < 2 * combat::kHitSumMs; after += 16) {
        Stub g;
        combat::Blame b;
        b.note(0, me(kUnarmed));
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 1000);
        g.hurt(23, true);
        int told = 0;
        for (uint64_t ms = 0;; ms += 16) {
            told += t.update(g, cfg, b, 200, false, 1016 + ms).damage;
            if (ms < after || !t.settled()) continue;
            lost += told != 23;
            slow += ms > std::max(after, combat::kHitSumMs) + 16;
            break;
        }
    }
    check(!lost, "a copy is made again once our blow on it is told");
    check(!slow, "and no later");
}

void hurts() {
    combat::HurtCheck h;
    int real = 0;  // what the server's hurts took from us: the guard against copies' blows gives back only what is over it
    h.given(180, 40, 1000);
    check(h.due(180, false, 1100, real) == -1, "the game's own damage is given time");
    check(h.due(140, false, 1300, real) == -1 && real == 0, "a hurt the game took needs nothing more");
    h.given(180, 40, 2000);
    h.given(180, 30, 2100);
    check(h.due(180, false, 2400, real) == 110 && real == 70, "one it did not take is set (both summed), and is not a copy's");
    check(h.due(180, false, 3000, real) == -1 && real == 70, "once");
    h.given(20, 50, 4000);
    check(h.due(20, false, 4400, real) == 0 && real == 90, "never below 0");
    h.given(100, 30, 5000);
    check(h.due(100, true, 5400, real) == -1 && real == 90, "nothing on the dead");
    h.given(100, 30, 6000);
    check(h.due(90, false, 6400, real) == 70 && real == 110, "one it took less than half of: only the rest is added");
}

void lives() {
    combat::Lives l;
    check(l.look(false) == 0 && l.look(true) == 0 && l.look(true) == 0, "the same life until we are back");
    check(l.look(false) == 1 && l.look(false) == 1, "one more when we are");
    for (int i = 0; i < 255; ++i) l.look(true), l.look(false);
    check(l.look(false) == 0, "after 255 it starts over");
    std::vector<uint8_t> hit(12), old(12);
    combat::sayLife(hit, 200);
    combat::sayLife(old, -1);
    check(hit.size() == 13 && combat::lifeSaid(hit, combat::kHitLifeAt) == 200, "a hit says the life at its end");
    check(old.size() == 12 && combat::lifeSaid(old, combat::kHitLifeAt) == -1, "or, when it is not known, nothing");
    std::vector<uint8_t> hp{130, 0, 0};
    check(combat::maxSaid(hp) == 0, "an older game does not say the most health");
    combat::sayMax(hp, 130);
    check(hp.size() == 3, "it is said after the life only");
    combat::sayLife(hp, 4);
    combat::sayMax(hp, 130);
    check(hp.size() == 6 && combat::maxSaid(hp) == 130 && combat::lifeSaid(hp, combat::kHealthLifeAt) == 4, "the most health, after the life");
    check(combat::fullness(130, 130, 164) == 1.0f, "a player at their most has a full bar, whatever others have");
    check(combat::fullness(65, 130, 164) == 0.5f && combat::fullness(82, 0, 164) == 0.5f, "half, by their most or by the largest seen");
    check(combat::fullness(0, 0, 0) == 0.0f, "nothing known: empty, no division by 0");
}

// A blow is told 0.2 s after it landed. Its player died and came back meanwhile: it is not told as one at the new life. Nor
// is one that landed in the frame of the news.
void blowsOfTheLifeBefore() {
    for (bool diesHere : {true, false}) {
        Stub g;
        combat::Blame b;
        b.note(0, me());
        combat::Config cfg;
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0, 3);
        g.hurt(40, true);
        t.update(g, cfg, b, 200, false, 10, 3);
        if (diesHere) t.update(g, cfg, b, 0, true, 40, 3);
        g.hurt(30, true);
        int told = 0, changes = 0;
        for (uint64_t now = 60; now < 1000; now += 16) {
            const combat::Outcome o = t.update(g, cfg, b, 200, false, now, 4);
            told += o.damage;
            changes += o.nextLife;
        }
        check(!told && changes == 1, diesHere ? "what the life before got is not told to the next" : "nor when its death was never seen here");
        g.hurt(25, true);
        t.update(g, cfg, b, 200, false, 1000, 4);
        check(t.update(g, cfg, b, 200, false, 1000 + combat::kHitSumMs, 4).damage == 25, "the next blow is");
    }
    {  // a shot in the frame of the news counts by its line, with no record; a record left from then blames us for nothing later
        Stub g;
        combat::Blame b;
        combat::Config cfg;
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0, 3);
        b.note(10, shotAt(5, 0, 0));
        g.hurt(30);
        int told = 0;
        for (uint64_t now = 10; now < 3000; now += 16) told += t.update(g, cfg, b, 200, false, now, 4).damage;
        check(!told, "nor a shot that landed in the frame of the news");
        g.byMe = true;
        t.update(g, cfg, b, 200, false, 3000, 5);
        g.hurt(20);
        for (uint64_t now = 3016; now < 4000; now += 16) told += t.update(g, cfg, b, 200, false, now, 5).damage;
        check(!told, "and what the game noted of the life before is forgotten");
    }
    // Its number is heard for the first time, or never (an older game).
    for (int life : {5, -1}) {
        Stub g;
        combat::Blame b;
        b.note(0, me());
        combat::Config cfg;
        combat::HealthTrack t;
        t.update(g, cfg, b, 200, false, 0);
        g.hurt(40, true);
        t.update(g, cfg, b, 200, false, 10);
        const combat::Outcome o = t.update(g, cfg, b, 200, false, 10 + combat::kHitSumMs, life);
        check(o.damage == 40 && !o.nextLife, life < 0 ? "an older game's player: told as before" : "a first number is no other life");
    }
}

// One player strikes another every 0.3 s; the other dies and is back `backMs` later, over and over. Each way takes `delay` ms,
// and now and then the line holds everything for 0.7 s. `passed`: the server passes the life on (an older one leaves it out).
struct Struck { int taken = 0, wrong = 0, deaths = 0; };
Struck struckOverAndOver(uint64_t delay, uint64_t backMs, bool passed) {
    struct News { uint64_t at; std::vector<uint8_t> data; int thrownAt; };
    std::deque<News> toVictim, toStriker;
    auto send = [&](std::deque<News>& line, uint64_t now, std::vector<uint8_t> data, int thrownAt = -1) {
        uint64_t at = (now % 2300 < 700 ? now - now % 2300 + 700 : now) + delay;
        if (!line.empty()) at = std::max(at, line.back().at);
        line.push_back({at, std::move(data), thrownAt});
    };
    Struck r;
    combat::Lives ours;  // the victim's game
    int hp = 200;
    uint64_t backAt = 0, saidAt = 0;
    std::vector<uint8_t> said;
    Stub copy;  // the striker's
    combat::Blame b;
    b.note(0, me());
    combat::Config cfg;
    cfg.death = true;
    combat::HealthTrack t;
    int theirHp = 0, theirLife = -1, body = -1, owedTo = -1;  // `body`: the life its copy is in, as far as it knew when it struck
    bool theirDead = false;
    for (uint64_t now = 1000; now < 41'000; now += 16) {
        // The victim's game: what came, then what it says of itself.
        if (backAt && now >= backAt) hp = 200, backAt = 0;
        for (; !toVictim.empty() && toVictim.front().at <= now; toVictim.pop_front()) {
            const News& n = toVictim.front();
            const int life = combat::lifeSaid(n.data, combat::kHitLifeAt);
            const int now1 = ours.look(hp <= 0);
            if (hp <= 0 || (life >= 0 && life != now1)) continue;
            uint16_t dmg = 0;
            std::memcpy(&dmg, n.data.data() + 2, 2);
            ++r.taken;
            r.wrong += n.thrownAt != now1;
            hp -= dmg;
            if (hp <= 0) ++r.deaths, backAt = now + backMs;
        }
        if (now >= saidAt + 33) {
            saidAt = now;
            const uint8_t life = ours.look(hp <= 0);
            std::vector<uint8_t> d(3);
            const int16_t h = static_cast<int16_t>(std::max(hp, 0));
            std::memcpy(d.data(), &h, 2);
            d[2] = hp <= 0;
            combat::sayLife(d, life);
            if (d != said) send(toStriker, now, d);
            said = d;
        }
        // The striker's: its blow lands (once it has heard of the other), then the news come, then it looks at the copy.
        if (now % 304 < 16 && copy.hp > 0 && body >= 0) {
            copy.hurt(60, true);
            if (owedTo < 0) owedTo = body;
        }
        for (; !toStriker.empty() && toStriker.front().at <= now; toStriker.pop_front()) {
            const std::vector<uint8_t>& d = toStriker.front().data;
            int16_t h = 0;
            std::memcpy(&h, d.data(), 2);
            theirHp = h, theirDead = d[2] != 0, theirLife = combat::lifeSaid(d, combat::kHealthLifeAt);
        }
        const combat::Outcome o = t.update(copy, cfg, b, theirHp, theirDead, now, theirLife);
        if (o.damage > 0) {
            std::vector<uint8_t> hit(12);
            const uint16_t dmg = static_cast<uint16_t>(o.damage);
            std::memcpy(hit.data() + 2, &dmg, 2);
            if (passed) combat::sayLife(hit, theirLife);
            send(toVictim, now, hit, owedTo);
        }
        if (t.settled()) owedTo = -1;
        if (o.respawn) copy = Stub{};
        body = theirLife;
    }
    return r;
}
void neverInTheNextLife() {
    int wrong = 0, wrongBefore = 0, deaths = 0, taken = 0, games = 0;
    for (uint64_t delay : {10, 60, 150, 300})
        for (uint64_t back : {20, 200, 1000, 3000}) {
            const Struck s = struckOverAndOver(delay, back, true);
            wrong += s.wrong, deaths += s.deaths, taken += s.taken, ++games;
            wrongBefore += struckOverAndOver(delay, back, false).wrong;
        }
    printf("       %d hurts taken, %d deaths: %d of another life, %d with a server that leaves it out\n", taken, deaths, wrong, wrongBefore);
    check(!wrong && deaths > 5 * games && wrongBefore > 20, "no hurt is taken that was thrown at another life");
}

void armour() {
    float none[combat::kArmourParts] = {-1, -1, -1, -1, -1, -1};
    check(combat::absorb(none, 40) == 40, "no armour: the whole hurt reaches health");
    float vest[combat::kArmourParts] = {-1, 150, -1, -1, -1, -1};
    check(combat::absorb(vest, 40) == 0 && vest[1] == 110, "a vest takes a hurt it can hold");
    check(combat::absorb(vest, 130) == 20 && vest[1] == 0, "what the vest cannot hold goes to health");
    check(combat::absorb(vest, 30) == 30, "a spent vest takes nothing");
    float two[combat::kArmourParts] = {10, 20, -1, -1, -1, -1};
    check(combat::absorb(two, 25) == 0 && two[1] == 0 && two[0] == 5, "the torso first, then the head");
    check(combat::absorb(two, -5) == 0 && two[0] == 5, "nothing taken from nothing");
}

void pushes() {
    check(combat::blowPushes(false, false, false, false), "a blow pushes a body on its feet");
    check(!combat::blowPushes(false, true, false, false), "not one that lies in a ragdoll: it slides and is hurt by the ground");
    check(!combat::blowPushes(true, false, false, false) && !combat::blowPushes(false, false, true, false) &&
              !combat::blowPushes(false, false, false, true), "nor one seated, climbing or swimming");
}
void hitReacts() {
    combat::HitReact r;
    check(r.update(200, false, 0, 1000) == 0, "the first health seen: nothing");
    check(r.update(180, false, 0, 1100) == 20, "a drop of 20 is felt");
    check(r.update(178, false, 0, 3000) == 0, "a drop of 2: nothing");
    check(r.update(150, false, 0, 3500) == 28, "a drop after the gap is felt (from the last seen health)");
    check(r.update(130, false, 0, 4000) == 0, "within the gap: nothing");
    check(r.update(100, false, 4500, 5000) == 0, "a drop of ours here: nothing");
    check(r.update(70, false, 4500, 6600) == 30, "ours long ago: felt");
    check(r.update(0, true, 0, 9000) == 0, "its death: nothing");
    check(r.update(200, false, 0, 12000) == 0, "alive again: the first health seen");
    check(r.update(260, false, 0, 13000) == 0, "health going up: nothing");
    check(r.update(0, false, 0, 14000) == 0 && r.update(200, false, 0, 15000) == 0, "health not known: starts over");
}

// The game's wounded mark, taken off a copy whose player is alive and up.
void wounds() {
    const combat::Wound none{}, marked{true, false}, out{true, true};
    check(combat::endsWound(marked, 150, false, false), "a wounded copy of a living player is mended");
    check(!combat::endsWound(none, 150, false, false), "one that is not wounded is left alone");
    check(!combat::endsWound(out, 150, false, false), "one knocked out here lies until it gets up by itself");
    check(!combat::endsWound(marked, 0, true, false) && !combat::endsWound(marked, 150, true, false), "its player is dead: left alone");
    check(!combat::endsWound(marked, 0, false, false), "its player's health is not known: left alone");
    check(!combat::endsWound(marked, 150, false, true), "its player is down: left alone");
    {
        combat::LimpEnd l;
        check(!l.step(1, false, 100, false, false, 1000) && !l.step(1, false, 100, false, false, 1900), "a limp is given a second");
        check(l.step(1, false, 100, false, false, 2000), "a copy that limps by itself is mended");
        check(!l.step(2, false, 100, false, false, 2500), "once a second at most");
        int more = 0;
        for (uint64_t t = 3000; t < 30000; t += 100) more += l.step(1, false, 100, false, false, t);
        check(more == combat::LimpEnd::kTries - 1, "a limp the game keeps putting back is let be");
        check(!l.step(0, false, 100, false, false, 40000) && !l.step(1, false, 100, false, false, 41000) && l.step(1, false, 100, false, false, 42000),
              "well for a while: a later one is mended");
        combat::LimpEnd m;
        for (uint64_t t = 1000; t < 9000; t += 500)
            check(!m.step(1, true, 20, false, false, t) && !m.step(1, false, 100, false, true, t) && !m.step(1, false, 0, true, false, t) &&
                      !m.step(4, false, 100, false, false, t) && !m.step(-1, false, 100, false, false, t),
                  "its player limps, lies or is dead, it is knocked out, or nothing is known: left alone");
    }
}

// Our blows at a copy with 150 of 150, one drop to each health of `to` a frame apart; what its player is told in all.
int told(std::initializer_list<int> to, bool shot = false, bool person = false) {
    combat::Blame b;
    combat::HealthTrack t;
    combat::Config cfg;
    cfg.person = person;
    Stub g;
    g.hp = g.most = 150;
    g.at[0] = 1;
    combat::Me m = shot ? shotAt(1, 0, 0) : me(0);
    m.blow = !shot;
    b.note(0, m);
    t.update(g, cfg, b, 150, false, 0);
    uint64_t now = 0;
    int sum = 0;
    for (int hp : to) {
        b.note(now += 17, m);
        g.hp = hp;
        sum += t.update(g, cfg, b, 150, false, now).damage;
    }
    return sum + t.update(g, cfg, b, 150, false, now + combat::kHitSumMs).damage;
}

void levelledBlows() {
    check(told({50, 50}) == combat::kHardBlow, "0x003280C0: 150 to 50 in two frames running is one hard blow");
    check(told({50}) == combat::kHardBlow && told({10}) == combat::kHardBlow, "a wound or a knock-out is a hard blow, not the health it sets");
    check(told({0}) == 150, "a blow that kills is told whole");
    check(told({50, 10}) == combat::kHardBlow, "a wound that ends in a knock-out is one");
    check(told({136, 50}) == combat::kHardBlow, "a plain blow and then a wound: one hard blow");
    check(told({50, 136}) == combat::kHardBlow + 14, "a plain blow after a wound counts too");
    check(told({50}, false, true) == 100 && told({50, 10}, false, true) == 140, "one of the street is wounded or knocked out by it");
    check(told({143, 143}) == 14, "two plain blows are two");
    check(told({40, 40}, true) == 220, "two bullets are two");

    // Knocked out by us; 1 s later, still in the fight, it wakes and the game sets its health to 75.
    combat::Blame b;
    combat::HealthTrack t;
    combat::Config cfg;
    Stub g;
    g.hp = g.most = 150;
    g.at[0] = 1;
    combat::Me m = me(0);
    m.blow = true;
    b.note(0, m);
    t.update(g, cfg, b, 150, false, 0);
    g.hp = 10;
    g.lies = true;
    t.update(g, cfg, b, 150, false, 17);
    check(t.update(g, cfg, b, 150, false, 17 + combat::kHitSumMs).damage == combat::kHardBlow && g.hp == 150, "a knock-out is told as a hard blow");
    b.note(1000, m);
    g.hp = 75;
    g.lies = false;
    int d = t.update(g, cfg, b, 150, false, 1000).damage;
    d += t.update(g, cfg, b, 150, false, 1000 + combat::kHitSumMs).damage;
    check(d == 0 && g.hp == 150, "waking up is no blow, and its health is put back");
    b.note(2000, m);
    g.hp = 141;
    d = t.update(g, cfg, b, 150, false, 2000).damage;
    check(d + t.update(g, cfg, b, 150, false, 2000 + combat::kHitSumMs).damage == 9, "the next blow counts again");
}

// We fight somebody whose player falls: the copy is told to lie down, and the game knocks it out for that.
void toldToLie() {
    combat::Blame b;
    combat::HealthTrack t;
    combat::Config cfg;
    Stub g;
    g.at[0] = 1;
    combat::Me m = me(0);
    m.blow = true;
    int sum = 0;
    uint64_t now = 0;
    auto frame = [&](int hp) {
        b.note(now += 17, m);
        g.hp = hp;
        sum += t.update(g, cfg, b, 200, false, now).damage;
        return g.hp;
    };
    frame(200);
    g.toldDown = true;
    check(frame(200) == 200 && frame(10) == 10 && frame(10) == 10, "left at the health the game gave it until it lies");
    g.toldDown = false;
    frame(10);
    for (int i = 0; i < 60; ++i) frame(g.hp);
    check(g.hp == 200, "it lies: its player's health again");
    check(sum == 0, "its fall is no blow of ours");

    // Our real blow as it is told to lie down still counts, and so does one after it.
    g.toldDown = true;
    frame(186);
    frame(10);
    g.toldDown = false;
    for (int i = 0; i < 60; ++i) frame(g.hp);
    check(sum == 14 && g.hp == 200, "a blow of ours in the same moment counts once");
    frame(180);
    for (int i = 0; i < 60; ++i) frame(g.hp);
    check(sum == 34, "and the next one too");
}

void peopleShoot() {
    const float from[3] = {10, 20, 5}, near3[3] = {10, 50, 8}, away[3] = {10, 900, 5};
    float at[3];
    combat::personShotAt(from, 0.0f, near3, at);
    check(at[0] == 10 && at[1] == 50 && std::fabs(at[2] - 8.3f) < 1e-4f, "a person shoots at whom they fight");
    combat::personShotAt(from, 0.0f, nullptr, at);
    check(std::fabs(at[0] - 10) < 1e-4f && std::fabs(at[1] - 60) < 1e-4f && at[2] == 5.5f, "with nobody named, the way they face");
    combat::personShotAt(from, 0.0f, away, at);
    check(std::fabs(at[1] - 60) < 1e-4f, "and with someone out of reach");
}

}  // namespace

void wreckShelterTests() {
    combat::WreckShelter s;
    check(s.step(false, false, 1000) == 0, "shelter: none needed on foot or in a whole car");
    check(s.step(true, false, 1100) == 1 && s.step(true, false, 1130) == 0, "shelter: in a wreck with its player alive, once");
    check(s.step(false, false, 3000) == 0 && s.on, "shelter: for a while after it got out");
    check(s.step(false, false, 3200) == -1 && !s.on, "shelter: then as it was");
    check(s.step(true, false, 5000) == 1 && s.step(true, true, 5030) == -1, "shelter: its player died: it may die too");
    check(s.step(true, true, 5060) == 0, "shelter: and stays so while its player is dead");
    combat::WreckShelter d;
    check(d.step(true, true, 100) == 0 && !d.on, "shelter: never for a dead player's copy");
}

int main() {
    wreckShelterTests();
    peopleShoot();
    geometry();
    reportedAndFollowed();
    shotsBlame();
    floor();
    deaths();
    unheldOnce();
    ramsAndPunches();
    byMeFilter();
    meleeFights();
    madeAgain();
    hurts();
    lives();
    blowsOfTheLifeBefore();
    neverInTheNextLife();
    armour();
    pushes();
    hitReacts();
    wounds();
    levelledBlows();
    toldToLie();
    if (fails) {
        printf("%d FAILED\n", fails);
        return 1;
    }
    printf("all passed\n");
    return 0;
}
