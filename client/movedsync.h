// Loose objects of the map that a player knocks over or pushes (W6, X7): moved.h has the message and the rules. Ours:
// the objects within 40 m are looked at 5 times a second (10 while one moves); one that starts to move by our doing is
// told until it rests. Theirs: the same object here goes where the other game has it, and again whenever the game makes
// it anew. Included by vimp.cpp after trafficsync.h, with the glide of propshare.h. Log: "moved:" lines.
// What a shot or an explosion of our player's moves is ours too, up to kShowM away (moved::Causes).
// Not told: doors, a sliding gate among them (doorsync.h), what a script made (propsync.h), what someone holds, and what the game's own people and cars move.
#pragma once
#include "moved.h"

namespace movedsync {

using namespace moved;
constexpr uint64_t kIsAttached = 0x40A63F48119529C5ull;   // IS_ENTITY_ATTACHED(entity)
constexpr uint64_t kGetRotation = 0x3CD34B701F635079ull;  // GET_ENTITY_ROTATION(entity, order)
constexpr uint64_t kIsMission = 0xB24B442EEC7E6F09ull;    // IS_ENTITY_A_MISSION_ENTITY(entity)
constexpr float kLookM = 40.f;     // ours
constexpr float kShowM = 80.f;     // theirs
constexpr size_t kMostRecs = 1024;  // as the server

struct Seen {
    Entity ref{};
    uint32_t model = 0;
    Track t;
    bool skip = false;  // a script's, or a door (doorsync.h)
    uint32_t look = 0;
};
struct Rec {
    Msg m;
    uintptr_t on = 0;  // the object it is shown on
    bool fresh = false;  // not yet given to it
    propshare::Glide glide;
    uint64_t at = 0;
};
struct State {
    bool active = false, broken = false;
    std::unordered_map<uintptr_t, Seen> seen;
    std::vector<Rec> recs;
    uint64_t lookAt = 0, budgetAt = 0, sumAt = 0;
    uint32_t looks = 0;
    int moving = 0;
    float budget = 0;
    uint32_t told = 0, got = 0, shown = 0, said = 0;
} g;
const Params k;
const propshare::Params glideParams;

void fault(const char* what) {
    g.broken = true;
    logf("moved: %s faulted (guarded): loose objects are not shared", what);
}
bool turnOf(const Entity& e, float r[3], bool& attached) {
    __try {
        attached = gta::invoke<BOOL>(kIsAttached, e) != 0;
        const Vector3 v = gta::invoke<Vector3>(kGetRotation, e, 2);
        r[0] = v.x, r[1] = v.y, r[2] = v.z;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool isDoor(const Entity& e, bool& door) {
    __try {
        door = vimp::gamehost::door_of({e.a, e.b}) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool put(const Entity& e, const float p[6]) {
    __try {
        ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, vec(p[0], p[1], p[2]), FALSE, FALSE, FALSE, -1.0f);
        ENTITY::SET_ENTITY_ROTATION(e, vec(p[3], p[4], p[5]), 2, TRUE);
        ENTITY::SET_ENTITY_VELOCITY(e, vec(0, 0, 0));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Still the object it was: its pool place may have been given to another.
bool still(uintptr_t p, Seen& s) { return s.ref.valid() && ENTITY::DOES_ENTITY_EXIST(s.ref) && resolveEntity(&s.ref) == p; }

propshare::Prop asProp(const Msg& m) {
    propshare::Prop p;
    std::memcpy(p.pos, m.pos, 12);
    std::memcpy(p.rot, m.rot, 12);
    return p;
}
Rec* recOf(uint32_t model, const float home[3]) {
    for (Rec& r : g.recs)
        if (r.m.model == model && apart(r.m.home, home) <= k.matchM) return &r;
    return nullptr;
}

void reset() {
    g.active = false;
    g.recs.clear();
    for (auto& [p, s] : g.seen) s.t.settle(s.t.pos, nowMs());
}

// The server's HELLO_OBJECTS (objsync.h) said it passes these on.
void answered(const std::vector<uint8_t>& b) {
    g.active = !b.empty() && (b[0] & OBJECTS_MOVES);
    if (g.active) logf("moved: the server shares the loose objects players move");
}

bool onBlob(uint8_t kind, const std::vector<uint8_t>& b, uint64_t now) {
    if (kind != KIND_OBJ_MOVED) return false;
    if (b.empty()) {  // another world (routing bucket): all of them back where they stood; the new one's follow
        for (Rec& r : g.recs) {
            auto s = g.seen.find(r.on);
            if (s == g.seen.end() || !still(r.on, s->second)) continue;
            const float* turn = s->second.t.homeRot;
            const float home[6] = {r.m.home[0], r.m.home[1], r.m.home[2], turn[0], turn[1], turn[2]};
            if (!put(s->second.ref, home)) return fault("putting an object back"), true;
            s->second.t.settle(r.m.home, now);
        }
        g.recs.clear();
        return true;
    }
    Msg m;
    if (!read(b, m)) return true;
    ++g.got;
    Rec* r = recOf(m.model, m.home);
    if (!r) {
        if (g.recs.size() >= kMostRecs) g.recs.erase(g.recs.begin());
        g.recs.emplace_back();
        r = &g.recs.back();
    }
    const bool here = r->on != 0;
    r->m = m;
    r->at = now;
    if (here) r->glide.move(glideParams, asProp(m), now);
    else r->glide.place(asProp(m));
    r->fresh = true;
    return true;
}

// How near the nearest other player (or the car they drive) is to it.
float nearestOther(const float p[3]) {
    float best = 1e9f;
    for (auto& [net, rm] : g_remotes) {
        if (rm.left || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        if (rm.kind == ENTITY_VEHICLE ? !trafficsync::remoteHasPlayer(net) : rm.kind != ENTITY_PLAYER) continue;
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE);
        const float at[3] = {c.x, c.y, c.z};
        best = std::fmin(best, apart(at, p));
    }
    return best;
}

void look(Ped me, uint64_t now) {
    ++g.looks;
    const Vector3 c = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float us[3] = {c.x, c.y, c.z};
    bool driving = false, rides = false;
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
        const Vehicle v = gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE);  // GET_VEHICLE_PED_IS_USING
        driving = v.valid() && pedInSeat(v, -1) == me;
        rides = !driving;
        if (driving) {
            const Vector3 vc = ENTITY::GET_ENTITY_COORDS(v, FALSE);
            us[0] = vc.x, us[1] = vc.y, us[2] = vc.z;
        }
    }
    int moving = 0;
    for (const clearworld::ObjectAt& o : clearworld::objectsByDistance(us)) {
        const uintptr_t p = o.ptr;
        const float* at = o.at;
        const float d = apart(at, us);
        auto f = g.seen.find(p);
        if (f == g.seen.end()) {
            if (d > kShowM) continue;
            Seen s;
            bool mission = false, door = false;
            if (!clearworld::refOf(p, s.ref, refbudget::For::Objects)) continue;
            if (!clearworld::guardedBool(kIsMission, s.ref, mission)) return fault("IS_ENTITY_A_MISSION_ENTITY");
            if (!isDoor(s.ref, door)) return fault("GET_DOOR_FROM_ENTITY");
            s.model = static_cast<uint32_t>(modelOf(s.ref));
            s.skip = mission || door || !s.model;
            s.t.first(at, now);
            f = g.seen.emplace(p, s).first;
        }
        Seen& s = f->second;
        s.look = g.looks;
        const Whose cause = s.skip ? Whose::Nobodys : boom::g_causes.of(s.t.pos, now);
        if (s.skip || (d > kLookM && cause != Whose::Ours && s.t.phase != Phase::Ours && s.t.phase != Phase::New)) continue;
        float rot[3] = {};
        if (s.t.wantsTurn(k, at, now)) {
            if (!still(p, s)) {
                s.look = 0;  // another object has its place now
                continue;
            }
            bool attached = false;
            if (!turnOf(s.ref, rot, attached)) return fault("reading an object");
            if (attached) {  // someone holds it: it stands again once let go
                s.t.known = false;
                s.t.settle(at, now);
                continue;
            }
        }
        const Phase was = s.t.phase;
        const Say say = s.t.step(k, at, rot, [&] {
            if (moving >= k.most || cause == Whose::Theirs) return false;
            return cause == Whose::Ours || (!rides && ourDoing(k, driving, d, nearestOther(at)));
        }, g.budget, now);
        moving += s.t.phase == Phase::Ours;
        if (say == Say::Nothing) continue;
        if (!isDoor(s.ref, s.skip)) return fault("GET_DOOR_FROM_ENTITY");
        if (s.skip) continue;  // a door just made was none yet when first asked: doorsync.h has it
        Msg m;
        m.model = s.model;
        std::memcpy(m.home, s.t.home, 12);
        m.rest = say == Say::Rests;
        std::memcpy(m.pos, at, 12);
        std::memcpy(m.rot, rot, 12);
        sendBlob(KIND_OBJ_MOVED, write(m));
        ++g.told;
        // Kept, so that it is put there again when the game makes it anew.
        Rec* r = recOf(m.model, m.home);
        if (!r) {
            if (g.recs.size() >= kMostRecs) g.recs.erase(g.recs.begin());
            g.recs.emplace_back();
            r = &g.recs.back();
        }
        r->m = m;
        r->on = p;
        r->fresh = r->glide.going = false;
        r->at = now;
        if (was != Phase::Ours && g.told <= 40)
            logf("moved: we moved 0x%08X of %.1f %.1f %.1f; told", m.model, m.home[0], m.home[1], m.home[2]);
    }
    g.moving = moving;
    for (auto it = g.seen.begin(); it != g.seen.end();) it = it->second.look == g.looks ? std::next(it) : g.seen.erase(it);
    // Which object here each one told is.
    for (Rec& r : g.recs) {
        if (auto s = g.seen.find(r.on); r.on && (s == g.seen.end() || s->second.model != r.m.model)) r.on = 0;
        if (r.on || (apart(r.m.home, us) > kShowM && apart(r.m.pos, us) > kShowM)) continue;
        float best = k.matchM;
        for (auto& [p, s] : g.seen)
            if (const float d = apart(s.t.home, r.m.home); !s.skip && s.model == r.m.model && d <= best) best = d, r.on = p;
        if (!r.on) continue;
        r.glide.place(asProp(r.m));
        r.fresh = true;
    }
}

// Each frame: theirs go where they were told, and are held there until they rest.
void show(uint64_t now) {
    for (Rec& r : g.recs) {
        if (!r.on) continue;
        auto f = g.seen.find(r.on);
        if (f == g.seen.end()) continue;
        Seen& s = f->second;
        if (r.fresh) {
            r.fresh = false;
            // As it stood on the map, to put it back so.
            if (bool attached = false; !s.t.known && still(r.on, s) && !turnOf(s.ref, s.t.homeRot, attached)) return fault("reading an object");
            s.t.theirs(r.m.home, now);
            ++g.shown;
        }
        if (s.t.phase != Phase::Theirs) continue;
        if (!still(r.on, s)) {
            g.seen.erase(f);
            r.on = 0;
            continue;
        }
        float p[6];
        const bool there = r.glide.read(glideParams, now, p);
        if (!put(s.ref, p)) return fault("putting an object where another game has it");
        if (there && (r.m.rest || now - r.at >= k.silentMs)) s.t.settle(r.m.pos, now);
    }
}

void step(Ped me, uint64_t now) {
    if (!g.active || g.broken || g_myId < 0 || population::g.posAt < 0) return;
    g.budget = std::fmin(k.perS, g.budget + k.perS * static_cast<float>(now - g.budgetAt) / 1000.f);
    g.budgetAt = now;
    show(now);
    if (!g.broken && now >= g.lookAt) {
        g.lookAt = now + (g.moving ? k.sendMs : 200);
        look(me, now);
    }
    if (now - g.sumAt < 60000) return;
    g.sumAt = now;
    if (g.told + g.got == g.said) return;
    g.said = g.told + g.got;
    logf("moved: %u told, %u heard, %u shown; %zu kept, %zu objects near", g.told, g.got, g.shown, g.recs.size(), g.seen.size());
}

}  // namespace movedsync
