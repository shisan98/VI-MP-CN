// Standing on something that moves (F17, X6): ride.h has the node and the rules. Ours: ten times a second, on which
// shared vehicle we stand and where. Theirs: while a player rides, their copy is attached to that vehicle here at that
// spot, so it goes with it frame by frame, and let go where it is when they are off it. Included by vimp.cpp.
// Log: "ride:" lines.
#pragma once
#include "ride.h"

namespace ridesync {

using ride::Spot;
constexpr uint64_t kAttach = 0x54F86920946442C7ull;      // ATTACH_ENTITY_TO_ENTITY
constexpr uint64_t kDetach = 0x4071352C9B321629ull;      // DETACH_ENTITY(entity, bool, bool)
constexpr uint64_t kAttachedTo = 0x6B68FAC1EAB5C3ADull;  // IS_ENTITY_ATTACHED_TO_ENTITY(a, b)
constexpr uint64_t kRotation = 0x3CD34B701F635079ull;    // GET_ENTITY_ROTATION(entity, order)
constexpr uint64_t kOffset = 0xD3651963B68394E5ull;      // GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(entity, coords)
const ride::Params k;

ride::Ours g_ours;
uint64_t g_lookAt = 0;
bool g_broken = false;

struct Held {
    ride::Node n;
    ride::Copy copy;
    Ped ped{};       // the copy as attached here, and to what
    Entity to{};
    uint64_t at = 0, checkAt = 0;
};
std::map<uint16_t, Held> g_held;

bool spotOn(Entity car, Ped ped, Spot& s) {
    __try {
        const Vector3 o = gta::invoke<Vector3>(kOffset, car, ENTITY::GET_ENTITY_COORDS(ped, FALSE));
        const Vector3 rp = gta::invoke<Vector3>(kRotation, ped, 2), rc = gta::invoke<Vector3>(kRotation, car, 2);
        s.off[0] = o.x, s.off[1] = o.y, s.off[2] = o.z;
        s.turn = ride::turnTo(rc.z, rp.z);
        return std::isfinite(o.x + o.y + o.z + s.turn);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool putOn(Ped ped, Entity car, const Spot& s) {
    __try {  // as a carried person (carry.h): no collision between the two
        gta::invoke<void>(kAttach, ped, car, 0, vec(s.off[0], s.off[1], s.off[2]), vec(0, 0, s.turn), FALSE, FALSE, FALSE, TRUE, 2);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool isOn(Ped ped, Entity car) {
    __try {
        return gta::invoke<BOOL>(kAttachedTo, ped, car) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void fault(const char* what) {
    if (!g_broken) logf("ride: %s faulted (guarded): players on cars are shown as before", what);
    g_broken = true;
}

void letGo(uint16_t id, Held& h) {
    if (!h.to.valid()) return;
    if (ENTITY::DOES_ENTITY_EXIST(h.ped) && ENTITY::DOES_ENTITY_EXIST(h.to) && isOn(h.ped, h.to))
        gta::invoke<void>(kDetach, h.ped, TRUE, TRUE);
    h.to = Entity{};
    h.ped = Ped{};
    h.copy = ride::Copy{};
    auto f = g_remotes.find(id);
    if (f == g_remotes.end()) return;
    Remote& rm = f->second;  // its walking orders are worked out again
    rm.follow.lastIssued = 0;
    rm.follow.lastTask = 0;
    rm.follow.standing = false;
    rm.psAt = 0;
    logf("ride: player %u (%s) is off it", id, rm.name.c_str());
}

// Something else holds the copy of player `id` now (heldbysync.h).
void leave(uint16_t id) {
    if (auto it = g_held.find(id); it != g_held.end()) letGo(id, it->second);
}

// Before the copy of player `id` is told to walk: whether what it stands on takes it along instead.
bool follow(uint16_t id, Ped ped, bool inVehicle, uint64_t now) {
    auto it = g_held.find(id);
    if (it == g_held.end()) return false;
    Held& h = it->second;
    Entity car{};
    if (h.n.net && !inVehicle && !g_broken)
        for (const auto& e : networkedEntities())
            if (e.net == h.n.net && e.vehicle) car = e.entity;
    if (!car.valid()) {
        letGo(id, h);
        return false;
    }
    const float dt = h.at ? static_cast<float>(now - h.at) : 0.f;
    h.at = now;
    bool put = false;
    if (!(h.to == car) || !(h.ped == ped)) {
        letGo(id, h);
        Spot here;
        if (!spotOn(car, ped, here)) return fault("reading where a copy is"), false;
        h.copy.start(k, here, h.n.at);
        TASK::CLEAR_PED_TASKS(ped, FALSE, FALSE);
        logf("ride: player %u stands on vehicle %u, at %.1f %.1f %.1f from its middle", id, h.n.net, h.n.at.off[0], h.n.at.off[1], h.n.at.off[2]);
        h.to = car;
        h.ped = ped;
        put = true;
    } else if (now >= h.checkAt) {
        h.checkAt = now + 500;
        put = !isOn(ped, car);
    }
    if (h.copy.step(k, h.n.at, dt)) put = true;
    if (put && !putOn(ped, car, h.copy.at)) {
        fault("attaching a copy");
        letGo(id, h);
        return false;
    }
    return true;
}

void stepOurs(Ped me, uint64_t now) {
    if (now - g_lookAt < k.lookMs || g_broken) return;
    g_lookAt = now;
    const uint8_t f = stateFlags(me);
    const bool can = !ENTITY::IS_ENTITY_DEAD(me) && !(f & (F_VEHICLE | F_JUMP | F_FALL | F_SWIM | F_CLIMB));
    ride::Look best;
    if (can) {
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        float nearest = 1e9f;
        for (const auto& e : networkedEntities()) {
            if (!e.vehicle) continue;
            const Vector3 c = ENTITY::GET_ENTITY_COORDS(e.entity, FALSE);
            if (std::hypot(c.x - at.x, c.y - at.y, c.z - at.z) > 12.f) continue;
            ride::Look l;
            l.net = static_cast<uint16_t>(e.net);
            if (!spotOn(e.entity, me, l.at)) return fault("reading where we stand");
            // What we are on goes first: one that drives beside it is not taken for it.
            const float d = l.net == g_ours.on ? -1.f : ride::away(k, l.at);
            if (d >= nearest || !ride::within(k, l.at, k.room)) continue;
            nearest = d;
            l.speed = ENTITY::GET_ENTITY_SPEED(e.entity);
            best = l;
        }
    }
    ride::Node n;
    const uint16_t was = g_ours.on;
    if (!g_ours.step(k, best, can, (f & GAIT_MASK) <= 1, now, n)) return;
    pushNode(static_cast<uint16_t>(g_myId), ride::NODE_RIDE, ride::write(n));
    if (n.net != was) logf(n.net ? "ride: we stand on vehicle %u; sent" : "ride: we are off vehicle %u; sent", n.net ? n.net : was);
}

// Each frame.
void step(Ped me, uint64_t now) {
    if (g_myId >= 0 && me.valid()) stepOurs(me, now);
    for (auto it = g_held.begin(); it != g_held.end();) {  // off it, or gone: also when nothing drives the copy (dead)
        const bool gone = g_remotes.find(it->first) == g_remotes.end();
        if (!gone && it->second.n.net) {
            ++it;
            continue;
        }
        letGo(it->first, it->second);
        it = g_held.erase(it);
    }
}

// A RIDE node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != ride::NODE_RIDE) return false;
    ride::Node n;
    if (ride::read(d, n)) g_held[from].n = n;
    return true;
}

// After WELCOME.
void hello() {
    g_ours = ride::Ours{};
    for (auto& [id, h] : g_held) letGo(id, h);
    g_held.clear();
}

}  // namespace ridesync
