// The game's trains, the same for everyone (K7): trains.h has the messages and the rules. Ours: four times a second, where
// our game's trains are. Theirs: while the server passes us another player's, ours go where theirs are. The game runs
// trains again (population.h turns them off) once the server has said HELLO_TRAINS (vimp_worldsync on). A train is never shared as a vehicle,
// and nothing here makes one. Included by vimp.cpp. Log: "trains:" lines.
// The natives, each read in this build's exe (seen in the game: the first three and the last); all do nothing with what is no train:
// GET_TRAIN_CAR (any of its cars) -> the first one; SET_TRAIN_SPEED (car, m/s): the whole train, at once;
// SET_MISSION_TRAIN_COORDS (car, position, heading): the game puts the train on the track there a little later, any
// train and not only a script's; SET_TRAIN_STOPS_FOR_STATIONS (car, bool); SET_RANDOM_TRAINS (bool): off, it
// also takes away the trains there are.
#pragma once
#include "trains.h"

namespace trainsync {

constexpr uint64_t kFirst = 0x5E32AF5A98E5F836ull, kSpeed = 0x0833504420459440ull, kPut = 0xADCBB200795B4854ull,
                   kStations = 0x55E0FF6EBE7D3FC8ull, kRandom = 0x817D5675EEA93911ull;
constexpr uintptr_t kTypeAt = 0xFA;  // docs/ENGINE-ADDRESSES.md
constexpr float kOnItM = 16.0f;      // on foot this close to a car's middle: we may stand on it

struct Mine {
    Entity first;
    uint8_t slot = 0, cars = 0;
    bool held = false, seen = false, through = false;  // through: told not to stop at stations
    bool whole = false;  // seen in two looks: while the game puts a train together, each car is a train of its own for a moment
    float tail = 0;  // how far ahead of its first car its last one is, the way the first one faces (m; under 0: behind)
    float ahead = 1;  // SET_TRAIN_SPEED goes by the way the train runs: -1 when its first car faces the other way
};
struct State {
    bool on = false, broken = false, random = false, said = false;
    std::vector<Mine> mine;
    uint8_t nextSlot = 0;
    uint64_t scanAt = 0, tellAt = 0, sumAt = 0;
    uint32_t told = 0;
    trains::Follower follow;
    bool following = false;
    uint16_t whose = 0;
} g;

void fault(const char* what) {
    if (!g.broken) logf("trains: %s faulted (guarded): trains are not shared", what);
    g.broken = true;
}

// Whether the vehicle at this pool pointer is a car of a train.
bool isTrainAt(uintptr_t p) {
    uint32_t v = 0;
    if (!p || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u || !readU32(p + kTypeAt, v)) return false;
    return (v & 0xFF) >= 12 && (v & 0xFF) <= 14;
}
bool isTrain(const Entity& e) { return isTrainAt(resolveEntity(&e)); }

bool firstOf(Entity car, Entity& first) {
    __try {
        first = gta::invoke<Entity>(kFirst, car);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault("GET_TRAIN_CAR"), false; }
}
bool setSpeed(Entity car, float speed) {
    __try {
        gta::invoke<void>(kSpeed, car, speed);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault("SET_TRAIN_SPEED"), false; }
}
bool put(Entity car, const Vector3& at, float heading) {
    __try {
        gta::invoke<void>(kPut, car, at, heading);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault("SET_MISSION_TRAIN_COORDS"), false; }
}
bool stations(Entity car, bool stop) {
    __try {
        gta::invoke<void>(kStations, car, stop ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault("SET_TRAIN_STOPS_FOR_STATIONS"), false; }
}
void random(bool on) {
    if (g.random == on) return;
    g.random = on;
    gta::invoke<void>(kRandom, on ? TRUE : FALSE);
}

// The trains our game has.
void scan(Ped me) {
    for (Mine& m : g.mine) m.whole = m.seen, m.seen = m.held = false, m.cars = 0, m.tail = 0;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const bool inside = pedread::read(me, pedread::State::in_any_vehicle) != 0;
    const Entity ride = inside ? gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE) : Entity{};  // GET_VEHICLE_PED_IS_USING
    for (uintptr_t p : poolEntries(2, 8192)) {
        if (!isTrainAt(p)) continue;
        Entity car, first;
        if (!clearworld::refOf(p, car)) continue;
        if (!firstOf(car, first)) return;
        if (!first.valid() || !ENTITY::DOES_ENTITY_EXIST(first)) continue;
        auto m = std::find_if(g.mine.begin(), g.mine.end(), [&](const Mine& x) { return x.first == first; });
        if (m == g.mine.end()) {
            if (g.mine.size() >= trains::kMaxTrains) continue;
            m = g.mine.insert(m, Mine{});
            m->first = first;
            m->slot = g.nextSlot++;
            logf("trains: our game has a train (model 0x%016llX): %u", (unsigned long long)modelOf(first), m->slot);
        }
        m->seen = true;
        ++m->cars;
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(car, FALSE), f = ENTITY::GET_ENTITY_COORDS(first, FALSE);
        const float h = ENTITY::GET_ENTITY_HEADING(first), tail = -std::sin(h) * (c.x - f.x) + std::cos(h) * (c.y - f.y);
        if (std::fabs(tail) > std::fabs(m->tail)) m->tail = tail;
        if (inside ? ride == car : std::hypot(c.x - at.x, c.y - at.y, c.z - at.z) < kOnItM) m->held = true;
    }
    for (auto it = g.mine.begin(); it != g.mine.end();) it = it->seen ? std::next(it) : g.mine.erase(it);
}

std::vector<trains::Ours> read() {
    std::vector<trains::Ours> out;
    for (Mine& m : g.mine) {
        if (!m.whole || !ENTITY::DOES_ENTITY_EXIST(m.first)) continue;
        trains::Ours o;
        const Vector3 at = ENTITY::GET_ENTITY_COORDS(m.first, FALSE);
        Vector3 vel{};
        guardedSpeedVec(m.first, vel);
        o.t.slot = m.slot, o.t.cars = m.cars, o.t.model = modelOf(m.first);
        o.t.pos[0] = at.x, o.t.pos[1] = at.y, o.t.pos[2] = at.z;
        o.t.heading = ENTITY::GET_ENTITY_HEADING(m.first);
        o.t.speed = -std::sin(o.t.heading) * vel.x + std::cos(o.t.heading) * vel.y;
        if (!m.through && std::fabs(o.t.speed) > 1.0f) m.ahead = o.t.speed < 0 ? -1.0f : 1.0f;  // the game still runs it
        o.held = m.held;
        out.push_back(o);
    }
    return out;
}

void hello() {
    if (g.on && !g.broken) random(false);
    const bool broken = g.broken, wasRandom = g.random;
    g = State{};
    g.broken = broken, g.random = wasRandom;
    if (!broken) sendBlob(trains::KIND_HELLO_TRAINS, {});
}

bool onBlob(uint8_t kind, const std::vector<uint8_t>& b, uint64_t now) {
    if (kind == trains::KIND_HELLO_TRAINS) {
        if (!g.on && !g.broken) logf("trains: the server shares them: the game runs its trains again");
        g.on = true;
        return true;
    }
    if (kind != trains::KIND_TRAINS) return false;
    uint16_t from = 0;
    uint32_t at = 0;
    std::vector<trains::Train> list;
    if (trains::read(b, from, at, list)) g.follow.heard(from, at, list, now);
    return true;
}

// Each frame.
void step(Ped me, uint64_t now) {
    if (g.broken) return;
    if (!g.on || g_myId < 0 || !me.valid()) {
        random(false);
        return;
    }
    if (now - g.scanAt >= 500) {
        g.scanAt = now;
        scan(me);
        if (g.broken) return;
    }
    const bool following = g.follow.follows(now);
    if (following != g.following || (following && g.follow.whose() != g.whose)) {
        g.following = following;
        g.whose = g.follow.whose();
        logf(following ? "trains: ours go where player %u's are" : "trains: ours are our own again (player %u's were not heard)", g.whose);
    }
    const std::vector<trains::Ours> ours = read();
    if (following) {
        const Vector3 p = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        const auto orders = g.follow.step(now, sharedNow(now), {p.x, p.y, p.z}, ours);
        // Never SET_RANDOM_TRAINS(false) here: it also takes away the trains there are, those that follow too.
        random(true);
        for (const trains::Order& o : orders)
            for (Mine& m : g.mine) {
                if (m.slot != o.slot) continue;
                if (!m.through && !stations(m.first, false)) return;
                m.through = true;
                if (o.put) {
                    logf("trains: train %u put at %.0f %.0f %.0f", m.slot, o.pos[0], o.pos[1], o.pos[2]);
                    // Seen in the game: the place is its last car's, and the heading the way it runs, not the way its first
                    // car faces (with those a train of four cars came down 70 m off, or running the other way).
                    const float x = o.pos[0] - std::sin(o.heading) * m.tail, y = o.pos[1] + std::cos(o.heading) * m.tail;
                    if (!put(m.first, vec(x, y, o.pos[2]), o.heading + (o.speed < 0 ? 3.14159265f : 0.0f))) return;
                    m.ahead = o.speed < 0 ? -1.0f : 1.0f;
                }
                if (!setSpeed(m.first, o.speed * m.ahead)) return;
            }
    } else {
        random(true);
        for (Mine& m : g.mine) {
            if (!m.through) continue;
            if (!stations(m.first, true)) return;
            m.through = false;
        }
    }
    // Where ours are, also while they follow: who follows us sees the same ones. Told with nobody in sight too: the server
    // passes them on to followers up to 1500 m away, further than it shows us players (vimp_range).
    if (now - g.tellAt >= (ours.empty() ? 1000 : trains::kTellMs)) {
        g.tellAt = now;
        std::vector<trains::Train> list;
        for (const trains::Ours& o : ours) list.push_back(o.t);
        sendBlob(trains::KIND_TRAINS, trains::write(sharedNow(now), list));
        ++g.told;
    }
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && (!ours.empty() || following))
            logf("trains: %zu here, told %u times; following %d (player %u: %zu, %zu paired, off by %.1f m at most, put %u times, "
                 "given up %u)", ours.size(), g.told, following, g.whose, g.follow.theirs(), g.follow.paired(), g.follow.offMax,
                 g.follow.puts, g.follow.gaveUp);
        g.sumAt = now;
        g.told = g.follow.puts = g.follow.gaveUp = 0;
        g.follow.offMax = 0;
    }
}

}  // namespace trainsync
