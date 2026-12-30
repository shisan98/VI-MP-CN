// The doors players open and shut (W7): doors.h has the message and the rules. Ours: the doors within 25 m are looked at
// 5 times a second, 10 while one moves; one that moves by our doing is told until it stands. Theirs: the same door here
// swings as far, and again when the game makes it anew. One that is locked here stays shut: the game refuses to move it.
// Included by vimp.cpp after movedsync.h. Log: "doors:" lines.
// Not shared: whether a door is locked (each game's scripts say so), and what the game's own people open.
#pragma once
#include "doors.h"

namespace doorsync {

using namespace doors;
namespace gh = vimp::gamehost;
constexpr float kShowM = 80.f;      // theirs
constexpr size_t kMostRecs = 1024;  // as the server
constexpr uint32_t kAsks = 15;      // of one object, a look each: 3 s
constexpr uint32_t kAskEvery = 10;  // ... then one look in so many: where we just arrived a door can take longer to be one

struct Seen {  // an object of the pool, asked whether it is a door: again and again, as a door just made is none yet
    Entity ref{};
    uint64_t door = 0;
    uint32_t asked = 0;
    uint32_t look = 0;
};
struct Known {
    Track t;
    uint32_t look = 0;
    float from = 0, want = 0;  // theirs: how it stood here, and how it should
};
struct Rec {
    Msg m;
    bool shown = false;  // given to the door that is in the world now
};
struct State {
    bool active = false, broken = false;
    std::unordered_map<uintptr_t, Seen> seen;
    std::unordered_map<uint64_t, Known> doors;
    std::unordered_map<uint64_t, Swing> swings;  // which way each door near us opens
    std::vector<Rec> recs;
    uint64_t lookAt = 0, sumAt = 0;
    uint32_t looks = 0;
    bool moving = false;
    uint32_t refused = 0, turned = 0;
    uint32_t told = 0, got = 0, shown = 0, locked = 0, said = 0;
} g;
const Params k;

void fault(const char* what) {
    g.broken = true;
    logf("doors: %s faulted (guarded): doors are not shared", what);
}
bool idOf(const Entity& e, uint64_t& id) {
    __try {
        id = gh::door_of({e.a, e.b});
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool stateOf(uint64_t id, bool& here, bool& locked, float& ratio) {
    __try {
        here = gh::door_here(id);
        locked = here && gh::door_locked(id);
        ratio = here ? gh::door_ratio(id) : 0.f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool move(uint64_t id, float ratio) {
    __try {
        gh::door_move(id, ratio);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

Rec& recOf(const Msg& m) {
    for (Rec& r : g.recs)
        if (r.m.id == m.id) return r;
    if (g.recs.size() >= kMostRecs) g.recs.erase(g.recs.begin());
    g.recs.emplace_back();
    return g.recs.back();
}

void reset() {
    g.active = false;
    g.recs.clear();
    g.doors.clear();
}

// The server's HELLO_OBJECTS (objsync.h) said it passes these on.
void answered(const std::vector<uint8_t>& b) {
    g.active = !b.empty() && (b[0] & OBJECTS_DOORS);
    if (g.active) logf("doors: the server shares the doors players open");
}

bool onBlob(uint8_t kind, const std::vector<uint8_t>& b, uint64_t now) {
    if (kind != KIND_DOOR) return false;
    if (g.broken) return true;
    if (b.empty()) {  // another world (routing bucket): all of them shut again; the new one's open doors follow
        for (const Rec& r : g.recs) {
            bool here = false, locked = false;
            float ratio = 0;
            if (!stateOf(r.m.id, here, locked, ratio) || (here && !locked && !move(r.m.id, 0))) return fault("shutting a door"), true;
            if (auto d = g.doors.find(r.m.id); d != g.doors.end()) d->second.t.theirs(k, true, now);
        }
        g.recs.clear();
        return true;
    }
    Msg m;
    if (!read(b, m)) return true;
    ++g.got;
    Rec& r = recOf(m);
    r.m = m;
    r.shown = false;
    g.lookAt = 0;  // shown at once
    return true;
}

// Theirs, once for each message, and again for a door the game has made anew.
void show(const float us[3], uint64_t now) {
    for (size_t i = 0; i < g.recs.size();) {
        Rec& r = g.recs[i];
        bool here = false, locked = false;
        float ratio = 0;
        if (moved::apart(r.m.pos, us) <= kShowM && !stateOf(r.m.id, here, locked, ratio)) return fault("reading a door");
        if (!here) r.shown = false;
        else if (!r.shown) {
            r.shown = true;
            if (locked) ++g.locked;
            else {
                auto d = g.doors.try_emplace(r.m.id, Known{Track(ratio), g.looks}).first;
                d->second.t.theirs(k, r.m.rest, now);
                d->second.from = ratio;
                d->second.want = r.m.shut() ? 0.f : r.m.ratio;
                if (!move(r.m.id, g.swings[r.m.id].order(d->second.want, us))) return fault("moving a door");
                if (++g.shown <= 40)
                    logf("doors: %016llX at %.1f %.1f %.1f: %.2f open in another game, %.2f here%s", (unsigned long long)r.m.id, r.m.pos[0],
                         r.m.pos[1], r.m.pos[2], r.m.ratio, ratio, r.m.rest ? ", at rest" : "");
            }
        }
        // A door is shut when the game makes it: nothing to keep of one that was shut.
        if (r.m.rest && r.m.shut() && (r.shown || !here)) g.recs.erase(g.recs.begin() + i);
        else ++i;
    }
}

void look(Ped me, uint64_t now) {
    ++g.looks;
    Vector3 c = entity_view::coords(me, FALSE);
    bool driving = false, rides = false;
    if (pedread::read(me, pedread::State::in_any_vehicle)) {
        const Vehicle car = PED::GET_VEHICLE_PED_IS_USING(me, FALSE);
        driving = car.valid() && pedInSeat(car, -1) == me;
        rides = !driving;
        if (driving) c = entity_view::coords(car, FALSE);
    }
    const float us[3] = {c.x, c.y, c.z};
    show(us, now);
    if (g.broken) return;
    g.moving = false;
    for (const clearworld::ObjectAt& o : clearworld::objectsByDistance(us)) {
        const uintptr_t p = o.ptr;
        const float* at = o.at;
        const float d = moved::apart(at, us);
        if (d > k.oursM) break;
        auto f = g.seen.find(p);
        if (f != g.seen.end() && resolveEntity(&f->second.ref) != p) g.seen.erase(f), f = g.seen.end();  // its place was given to another
        if (f == g.seen.end()) {
            Seen s;
            if (!clearworld::refOf(p, s.ref, refbudget::For::Objects)) continue;
            f = g.seen.emplace(p, s).first;
        }
        if (!f->second.door) {
            const uint32_t nth = f->second.asked++;
            if ((nth < kAsks || nth % kAskEvery == 0) && !idOf(f->second.ref, f->second.door)) return fault("asking whether an object is a door");
        }
        f->second.look = g.looks;
        const uint64_t id = f->second.door;
        if (!id) continue;
        bool here = false, locked = false;
        float ratio = 0;
        if (!stateOf(id, here, locked, ratio)) return fault("reading a door");
        if (!here) continue;
        Known& n = g.doors.try_emplace(id, Known{Track(ratio), 0}).first->second;
        n.look = g.looks;
        if (std::fabs(ratio) < 0.05f && !g.swings[id].known) {
            const Vector3 o = ENTITY::GET_ENTITY_COORDS(f->second.ref, FALSE);
            const float stands[3] = {o.x, o.y, o.z};
            g.swings[id].shut(stands, ENTITY::GET_ENTITY_HEADING(f->second.ref) * 0.01745329252f);
        }
        if (n.t.phase == Phase::Theirs && n.want != 0 && g.swings[id].wrong(n.from, n.want, ratio)) {
            if (++g.turned <= 20) logf("doors: %016llX went to %.2f, not %.2f: told the other way", (unsigned long long)id, ratio, n.want);
            n.from = ratio;  // once
            if (!move(id, g.swings[id].sent)) return fault("moving a door");
        }
        const Say say = n.t.step(k, ratio, [&] {
            const float other = movedsync::nearestOther(at);
            const bool ours = !rides && ourDoing(k, driving, n.t.last, d, other);
            if (!ours && ++g.refused <= 20)
                logf("doors: %016llX moves, not by us: %.1f m from us, %.1f from the nearest other player%s", (unsigned long long)id, d,
                     other < 1e8f ? other : -1.f, rides ? ", we ride" : "");
            return ours;
        }, now);
        g.moving |= n.t.phase != Phase::Stands;
        if (say == Say::Nothing) continue;
        Msg m;
        m.id = id;
        std::copy(at, at + 3, m.pos);
        m.rest = say == Say::Rests;
        m.ratio = std::clamp(ratio, -1.f, 1.f);
        sendBlob(KIND_DOOR, write(m));
        Rec& r = recOf(m);  // so that it stands so when the game makes it anew
        r.m = m;
        r.shown = true;
        if (++g.told <= 40 && m.rest)
            logf("doors: we left %016llX at %.1f %.1f %.1f %.2f open; told", (unsigned long long)id, at[0], at[1], at[2], ratio);
    }
    for (auto it = g.seen.begin(); it != g.seen.end();) it = it->second.look == g.looks ? std::next(it) : g.seen.erase(it);
    for (auto it = g.doors.begin(); it != g.doors.end();)
        it = it->second.look == g.looks || it->second.t.phase == Phase::Theirs ? std::next(it) : g.doors.erase(it);
}

void step(Ped me, uint64_t now) {
    if (!g.active || g.broken || g_myId < 0 || population::g.posAt < 0 || !me.valid()) return;
    if (now >= g.lookAt) {
        g.lookAt = now + (g.moving ? 100 : 200);
        look(me, now);
    }
    if (now - g.sumAt < 60000) return;
    g.sumAt = now;
    if (g.told + g.got == g.said) return;
    g.said = g.told + g.got;
    logf("doors: %u told, %u heard, %u shown, %u locked here; %zu kept, %zu near", g.told, g.got, g.shown, g.locked, g.recs.size(), g.doors.size());
}

}  // namespace doorsync
