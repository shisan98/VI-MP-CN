// FiveM's gameEventTriggered in the game: what gameevents.h decides, asked of the game and handed to the scripts.
// Included by vimp.cpp inside its namespace, after npcsync.h and entityPool. Log lines start "gameevents:".
//
// - Nothing runs, and nothing goes to the server, until a resource listens to gameEventTriggered. Then blob HELLO_DAMAGE
//   goes once; a server that knows it tells us (DAMAGE) of the hits and deaths of the players and shared people in
//   range. An older server says nothing: then only what this game sees itself is told.
// - CEventNetworkEntityDamage: our own ped every frame, the people this game runs (not the copies: their losses are put
//   back, combatsync.h) kPeopleEveryMs apart, within kPeopleM.
// - CEventNetworkPlayerEnteredVehicle: us and the copies of the other players, kSeatsEveryMs apart.
// - Who a person was hurt by is asked of any that is not simplified (canAsk): the game answers right for people with no
//   damage part (measured 2026-12-24: every person hurt had none). Who killed them, too.
#pragma once

namespace gesync {

using namespace gevents;

constexpr uint64_t kPeopleEveryMs = 200, kSeatsEveryMs = 200;
constexpr float kPeopleM = 150.0f;
constexpr uint64_t kSourceOfDeath = 0x147B8D736C3749B2ull, kCauseOfDeath = 0x4D2D23A6E9001BD5ull;

bool g_said = false, g_answered = false;  // HELLO_DAMAGE this session: ours, and the server's
uint64_t g_peopleAt = 0, g_seatsAt = 0, g_logAt = 0;
Seats g_seats;
struct Told { uint32_t own = 0, people = 0, server = 0, noCopy = 0, seats = 0, faults = 0; } g_told, g_logged;

PersonLosses::Key keyOf(const Entity& e) { return {e.a, e.b}; }

bool guardedLife(Ped p, int& health, bool& dead) {
    __try {
        if (!ENTITY::DOES_ENTITY_EXIST(p)) return false;
        dead = ENTITY::IS_ENTITY_DEAD(p) != 0;
        health = dead ? 0 : ENTITY::GET_ENTITY_HEALTH(p);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedDeath(Ped p, Entity& by, uint32_t& weapon) {
    __try {
        by = gta::invoke<Entity>(kSourceOfDeath, p);
        weapon = static_cast<uint32_t>(gta::invoke<uint64_t>(kCauseOfDeath, p));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedByMe(Ped p, Ped me, bool& yes) {
    __try {
        yes = ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(p, me, TRUE, TRUE) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedVehicle(Ped p, Vehicle& v) {
    __try {
        v = Vehicle{};
        if (pedread::read(p, pedread::State::in_any_vehicle)) v = gta::invoke<Entity>(0xE5D157829F6B52FEull, p, FALSE);  // GET_VEHICLE_PED_IS_USING
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedPos(Entity e, Vector3& at) {
    __try {
        at = ENTITY::GET_ENTITY_COORDS(e, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Death as the game has it, for what we do not know ourselves.
void fillDeath(Ped p, Entity& by, uint32_t& weapon) {
    if ((by.valid() && weapon) || !csync::hasDamage(p)) return;
    Entity who{};
    uint32_t what = 0;
    if (!guardedDeath(p, who, what)) {
        ++g_told.faults;
        return;
    }
    if (!by.valid()) by = who;
    if (!weapon && what != csync::kNoWeapon) weapon = what;  // kNoWeapon: what a HURT with none is given as
}

void tell(Entity victim, Entity by, const Loss& l) {
    scripts::gameEvent("CEventNetworkEntityDamage",
                       damageArgs(scripts::handle(victim), scripts::handle(by), l, l.weapon && combat::isMelee(arm::normalize(l.weapon))));
}

// The ped of a player or a shared person here; not valid: no copy.
Entity pedOf(uint16_t net, Ped me) {
    if (!net) return Entity{};
    if (static_cast<int>(net) == g_myId) return me;
    auto f = g_remotes.find(net);
    if (f != g_remotes.end() && f->second.kind != ENTITY_VEHICLE && f->second.spawned && !f->second.left && ENTITY::DOES_ENTITY_EXIST(f->second.ped))
        return f->second.ped;
    return Entity{};
}

// Blobs 84 and 85; false: not one of these.
bool onBlob(uint8_t kind, const std::vector<uint8_t>& b) {
    if (kind == KIND_HELLO_DAMAGE) {
        g_answered = true;
        logf("gameevents: the server tells us of the damage around us");
        return true;
    }
    if (kind != KIND_DAMAGE) return false;
    Damage d;
    if (!scripts::gameEventsWanted() || !readDamage(b, d)) return true;
    const Ped me = pedread::local_ped();
    const Entity victim = pedOf(d.victim, me);
    if (!victim.valid() || static_cast<int>(d.victim) == g_myId) {  // our own losses we see ourselves
        ++g_told.noCopy;
        return true;
    }
    ++g_told.server;
    tell(victim, pedOf(d.attacker, me), {d.attacker, d.weapon, d.damage, d.fatal});
    return true;
}

void ownStep(Ped me, uint64_t now) {
    int health = 0;
    bool dead = false;
    if (!guardedLife(me, health, dead)) return;
    for (Loss l : g_own.update(keyOf(me), health, dead, now)) {
        Entity by = pedOf(l.attacker, me);
        if (l.fatal && !l.attacker) fillDeath(me, by, l.weapon);
        ++g_told.own;
        tell(me, by, l);
    }
}

// The game may be asked who hurt it: a person that lost health has a health part, and one with a flags part is not one
// of the simplified far ones, which take the game down.
bool canAsk(Ped p) { return csync::hasDamage(p) || (csync::hasHealth(p) && csync::hasFlags(p)); }

// A person here died: who the game says did it goes before what we worked out (`by`, `weapon`), as its record of who hurt
// them keeps naming us when someone else finishes them. Nobody named, or themselves (a fall): what we worked out stays.
void personDeath(Ped p, Ped me, Entity& by, uint32_t& weapon) {
    if (!canAsk(p)) return;
    Entity who{};
    uint32_t what = 0;
    if (!guardedDeath(p, who, what)) {
        ++g_told.faults;
        return;
    }
    if (!who.valid() || who == p) return;
    Vehicle car{};
    if (who == me || (guardedVehicle(me, car) && car.valid() && who == car)) {
        by = me;  // the weapon stays ours: 0 for a car
        return;
    }
    by = who;
    weapon = what == csync::kNoWeapon ? 0 : what;
}

// Whether we did something lately that can have hurt a ped at `at`, and with what (a car: weapon 0).
bool didLately(Ped me, const Vector3& at, uint64_t now, uint32_t& weapon) {
    const float p[3] = {at.x, at.y, at.z};
    const combat::Blame& b = csync::g_blame;
    const bool shot = b.shotAt(p, now), blow = b.meleeHit(p, now);
    if (shot || blow) {
        const uint64_t held = wsync::sendable(me, currentWeapon(me));
        weapon = static_cast<uint32_t>(blow && !shot ? combat::blowWeapon(held) : held);
        return true;
    }
    return b.rammed(p, now);
}

void peopleStep(Ped me, uint64_t now) {
    if (now - g_peopleAt < kPeopleEveryMs) return;
    g_peopleAt = now;
    std::set<PersonLosses::Key> skip = {keyOf(me)};
    for (auto& [id, rm] : g_remotes)
        if (rm.spawned) skip.insert(keyOf(rm.ped));
    Vector3 mine{};
    if (!guardedPos(me, mine)) return;
    g_people.begin();
    for (const Entity& p : entityPool(3)) {
        const auto key = keyOf(p);
        Vector3 at{};
        int health = 0;
        bool dead = false;
        if (skip.count(key) || !guardedPos(p, at)) continue;
        const float dx = at.x - mine.x, dy = at.y - mine.y, dz = at.z - mine.z;
        if (dx * dx + dy * dy + dz * dz > kPeopleM * kPeopleM) continue;
        if (!guardedLife(p, health, dead)) continue;
        const auto s = g_people.look(key, health, dead);
        if (!s.changed) continue;
        Loss l{0, 0, s.damage, s.died};
        Entity by{};
        if (s.byPlayer) {
            l.weapon = s.hurt.weapon;
            by = pedOf(s.hurt.attacker, me);
        } else {
            bool recorded = false;
            uint32_t weapon = 0;
            const bool lately = didLately(me, at, now, weapon);
            const bool asked = canAsk(p);
            if (asked && !guardedByMe(p, me, recorded)) ++g_told.faults;
            if (g_people.ours(key, recorded, lately, s.damage, s.died)) {
                by = me;
                // Ours for sure: a shot of ours whose line we had wrong still gives the weapon.
                if (!lately && csync::g_blame.shotLately(now)) weapon = static_cast<uint32_t>(wsync::sendable(me, currentWeapon(me)));
                l.weapon = weapon;
            }
            if (s.died) personDeath(p, me, by, l.weapon);
            // Why it was or was not put on us, the first few times and then ever less.
            static uint32_t said = 0;
            if (csync::often(++said))
                logf("gameevents: a person lost %d%s: %s (asked %d, record names us %d, damage part %d; lately ours %d, "
                     "%zu shots noted; %u so far)", s.damage, s.died ? " and died" : "",
                     by == me ? "ours" : by.valid() ? "someone else's" : "nobody known", asked, recorded, csync::hasDamage(p),
                     lately, csync::g_blame.shots.size(), said);
        }
        ++g_told.people;
        tell(p, by, l);
    }
    g_people.end();
}

void seatsStep(Ped me, uint64_t now) {
    if (now - g_seatsAt < kSeatsEveryMs) return;
    g_seatsAt = now;
    const auto look = [](uint16_t id, Ped ped, int64_t player) {
        Vehicle v{};
        if (!guardedVehicle(ped, v) || !g_seats.entered(id, keyOf(v))) return;
        ++g_told.seats;
        scripts::gameEvent("CEventNetworkPlayerEnteredVehicle", {player, scripts::handle(v)});
    };
    look(static_cast<uint16_t>(g_myId), me, gta::invoke<int>(0x26A8372BB81C7A4Full));  // GET_PLAYER_INDEX
    for (auto& [id, rm] : g_remotes) {
        if (id == kMirrorId || rm.kind != ENTITY_PLAYER) continue;
        if (rm.spawned && !rm.left && ENTITY::DOES_ENTITY_EXIST(rm.ped)) look(id, rm.ped, scripts::kRemotePlayer + id);
        else g_seats.forget(id);
    }
}

// Left the server, or joined one: the next listener says HELLO_DAMAGE again.
void reset() {
    g_said = g_answered = false;
    g_own.reset();
    g_people.reset();
    g_seats.reset();
}

// Once a frame, after csync::step (what a copy's own blows took from us here is given back by then).
void step(Ped me, uint64_t now) {
    if (g_myId < 0 || !scripts::gameEventsWanted()) {
        g_own.reset();
        g_people.reset();
        g_seats.reset();
        return;
    }
    if (!g_said) {
        g_said = true;
        sendBlob(KIND_HELLO_DAMAGE, {});
        logf("gameevents: a resource listens to gameEventTriggered");
    }
    if (!me.valid()) return;
    ownStep(me, now);
    peopleStep(me, now);
    seatsStep(me, now);
    if (now - g_logAt >= 60000 && std::memcmp(&g_told, &g_logged, sizeof g_told) != 0) {
        g_logAt = now;
        g_logged = g_told;
        logf("gameevents: told of %u losses of ours, %u of people here, %u from the server (%u with no copy here, server %s), "
             "%u times into a vehicle; %u faults", g_told.own, g_told.people, g_told.server, g_told.noCopy,
             g_answered ? "answered" : "did not answer", g_told.seats, g_told.faults);
    }
}

}  // namespace gesync
