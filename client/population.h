// How many people and cars the game makes of its own: vimp_npc_dense and vimp_traffic_dense of the server, 0 (none) to
// 100 (the game's usual number), each on its own.
// - Shared (vimp_worldsync on: it answers HELLO_NPCS and HELLO_TRAFFIC; npcsync.h, trafficsync.h): everyone sees the same.
// - Not shared (off, the default): each game has its own (local()). What one player sees parked or driving by is not in
//   the other's game.
// - At 0, with no server, or with one from before these settings that shares none: a world of players and their cars.
//   All of the below.
//
// Included inside vimp.cpp's namespace, after freeroam.h.
// What it does while none are made:
// - Every frame: people, scenario people, ambient people, traffic, random and parked car densities at 0.
// - Once: no random trains, boats or police cars (back with a traffic of our own; trainsync.h turns the trains on again with vimp_worldsync on).
// - Once the world is up, then every 60 s: CLEAR_AREA around us (the game's own people and cars; mission entities,
//   which our copies of players and their cars and the cars we drive are, stay).
// - Also every frame the ambient traffic's range at 0, and once in a server without traffic DISABLE_AMBIENT_ROAD_POPULATION (VI's own
//   natives; guarded, their arguments are a guess). The density natives alone did not lower anything in the test
//   of 2026-12-10 (52 people and 42 vehicles in the pools at the start, 191 and 278 an hour later).
// - Once the world is up, a population sphere over the whole map with
//   no people and no traffic (_INSERT_POP_MULTIPLIER_SPHERE, radius 30 km) and the vehicle generators (the cars
//   parked along the streets) off over the whole map (SET_ALL_VEHICLE_GENERATORS_ACTIVE_IN_AREA), the generators
//   again with every clear. Both are GTA V's signatures: each is looked up in this game's native table first and
//   called under a guard; one that faults is not called again. From elaaabozak's VI-MP (see below).
// - The measure: "population: N people, M vehicles within 150 m (pools P, V)" in vimp.log: the game's entity
//   pools walked, each entity's position read where our own ped's is (found once by looking for our coordinates
//   in it), so it counts what the player can see; players and our copies included. Before the first clear, 10 s
//   after it, and every 60 s.
//
// The population sphere and the generators (StopPopulationGuarded) are taken from elaaabozak's VI-MP
// (https://github.com/elaaabozak/VI-MP, commit 6a80b04, plugin/vimp_sync.cpp), GPL-3.0-or-later, Copyright (c)
// elaaabozak and the VI-MP contributors. Changed: each native is checked with nativeExists first, the two are guarded
// apart, and the sphere is removed when people or traffic are made.
#pragma once

namespace population {

struct State {
    bool started = false;
    uint64_t upSince = 0, lastClear = 0, lastCount = 0;
    int clears = 0;
    bool afterLogged = false;
    int posAt = -1;       // where an entity keeps its position (-1: not looked for, -2: not found)
    int beforePeds = 0, beforeVehs = 0;  // within 150 m just before a clear, for "cleared: N fewer"
    bool oneSecLogged = true;
    bool roadsOff = false;
    uint64_t joinedAt = 0, joined = 0;  // when a server let us in, and the session it was (roadsMayGo)
    bool ownTraffic = false;
    int howSaid = 0;  // people and traffic: none, our own or shared, as last logged
} g;

// Our ped's position inside its entity: three floats within 0.5 m of our coordinates, either in the entity itself
// (up to +0x1000) or one pointer away (a pointer in its first 0x200 bytes, then up to +0x200 into what it points
// at: a transform kept apart). Found once; "population: an entity's position is at ..." in the log.
int g_posPtr = -1;  // -1: in the entity itself; else the pointer's offset and posAt is into what it points at

bool posNear(uintptr_t a, const Vector3& at) {
    float x = 0, y = 0, z = 0;
    if (!readF32(a, x) || !readF32(a + 4, y) || !readF32(a + 8, z)) return false;
    return std::fabs(x - at.x) < 0.5f && std::fabs(y - at.y) < 0.5f && std::fabs(z - at.z) < 0.5f;
}

void findPos(Ped me) {
    uintptr_t e = resolveEntity(&me);
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    g.posAt = -2;
    if (!e) {
        logf("population: our ped did not resolve to an entity; counting whole pools");
        return;
    }
    for (int o = 0; o < 0x1000 && g.posAt < 0; o += 4)
        if (posNear(e + o, at)) g.posAt = o, g_posPtr = -1;
    for (int a = 0; a < 0x200 && g.posAt < 0; a += 8) {
        uint64_t q = 0;
        if (!readU64(e + a, q) || !plausiblePtr(q)) continue;
        for (int o = 0; o < 0x200; o += 4)
            if (posNear(q + o, at)) { g.posAt = o, g_posPtr = a; break; }
    }
    if (g.posAt >= 0 && g_posPtr < 0) logf("population: an entity's position is at +0x%X (from our ped)", g.posAt);
    else if (g.posAt >= 0) logf("population: an entity's position is at [+0x%X]+0x%X (from our ped)", g_posPtr, g.posAt);
    else logf("population: our position (%.1f %.1f %.1f) not found in our entity at %p; counting whole pools", at.x, at.y, at.z,
              reinterpret_cast<void*>(e));
}

bool entityPos(uintptr_t e, float& x, float& y, float& z) {
    uintptr_t base = e;
    if (g_posPtr >= 0) {
        uint64_t q = 0;
        if (!readU64(e + g_posPtr, q) || !plausiblePtr(q)) return false;
        base = q;
    }
    return readF32(base + g.posAt, x) && readF32(base + g.posAt + 4, y) && readF32(base + g.posAt + 8, z);
}

int nearCount(int type, const Vector3& at, float radius, int& total) {
    auto all = poolEntries(type, 8192);
    total = static_cast<int>(all.size());
    if (g.posAt < 0) return total;
    int n = 0;
    for (uintptr_t e : all) {
        float x = 0, y = 0, z = 0;
        if (!entityPos(e, x, y, z)) continue;
        float dx = x - at.x, dy = y - at.y, dz = z - at.z;
        n += dx * dx + dy * dy + dz * dz <= radius * radius;
    }
    return n;
}

void count(Ped me, const char* when) {
    if (g.posAt == -1) findPos(me);
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    int pedsAll = 0, vehsAll = 0;
    int peds = nearCount(3, at, 150.f, pedsAll), vehs = nearCount(2, at, 150.f, vehsAll);
    if (!std::strcmp(when, "1 s after clearing")) {
        logf("population: the clear took away %d people and %d vehicles within 150 m (%d and %d left)", g.beforePeds - peds,
             g.beforeVehs - vehs, peds, vehs);
        return;
    }
    if (std::strstr(when, "before clearing")) g.beforePeds = peds, g.beforeVehs = vehs;
    logf("population: %d people, %d vehicles within 150 m (pools %d, %d) (%s)", peds, vehs, pedsAll, vehsAll, when);
}

// VI's own switches for traffic; guarded (verified in client/host/natives.h).
bool guardedRoads(bool disable) {
    __try {
        gta::invoke<void>(0x577DA37A39233D5Cull, disable ? TRUE : FALSE, disable ? TRUE : FALSE);  // DISABLE_AMBIENT_ROAD_POPULATION
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// DISABLE_AMBIENT_ROAD_POPULATION is not called until the server has had time to say whether there is traffic: a server
// with it had the roads turned off and on again at every start, and the game parked no more cars after that: 119 around us
// before a server's restart, 0 to 2 after it (25 Dec 2026). By session: joining again can take less than a frame.
constexpr uint64_t kRoadsWaitMs = 15000;
bool roadsMayGo(uint64_t now) {
    if (g_myId < 0) return false;
    if (g.joined != g_session) {
        g.joined = g_session;
        g.joinedAt = now;
    }
    return now - g.joinedAt >= kRoadsWaitMs;
}
bool guardedRoadsOff() { return guardedRoads(true); }
// The population sphere (its id, -1 none) and the vehicle generators.
constexpr uint64_t kInsertPopSphere = 0x2E89A454BD6A8373ull;  // _INSERT_POP_MULTIPLIER_SPHERE(pos, radius, peds, cars, bool, bool) -> id
constexpr uint64_t kRemovePopSphere = 0xE6869BECDD8F2403ull;  // _REMOVE_POP_MULTIPLIER_SPHERE(id, bool)
constexpr uint64_t kGeneratorsInArea = 0x62AF3F33444ECB04ull;  // SET_ALL_VEHICLE_GENERATORS_ACTIVE_IN_AREA(min, max, bool, bool)
struct Empty {
    int sphere = -1;
    bool sphereBroken = false, generatorsBroken = false, said = false;
} g_empty;

bool guardedPopSphere(int& id) {
    __try {
        id = gta::invoke<int>(kInsertPopSphere, Vector3{}, 30000.0f, 0.0f, 0.0f, FALSE, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedRemovePopSphere(int id) {
    __try {
        gta::invoke<void>(kRemovePopSphere, id, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedGenerators(bool on) {
    Vector3 lo{}, hi{};
    lo.x = lo.y = -30000.0f, lo.z = -2000.0f;
    hi.x = hi.y = 30000.0f, hi.z = 5000.0f;
    __try {
        gta::invoke<void>(kGeneratorsInArea, lo, hi, on ? TRUE : FALSE, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Another player's game fills the street around us with cars (npcowner::yieldsAround), for kTheirsMs: then ours makes none
// by every means of a server without traffic. The densities alone left it making them: some 180 cars of its own in the
// pool, and their drivers deleted 1,000 a minute (24 Dec 2026).
constexpr uint64_t kTheirsMs = 3000;
struct Theirs {
    bool on = false;
    uint64_t since = 0;
} g_theirs;
bool carsTheirs() { return g_theirs.on; }
void theirsStep(uint64_t now) {
    const bool is = trafficsync::yieldsAround();
    if (is == g_theirs.on) {
        g_theirs.since = now;
        return;
    }
    if (now - g_theirs.since < kTheirsMs) return;
    g_theirs.on = is;
    g_theirs.since = now;
    logf("population: the cars around us are %s", is ? "another player's game's: ours makes none" : "ours to make again");
}

// Whether our game makes people and cars, to share or of its own.
bool people() { return npcsync::makes() || npcsync::local(); }
bool driving() { return trafficsync::local() || (trafficsync::makes() && trafficsync::drivenActive() && !carsTheirs()); }
bool parking() { return trafficsync::local() || (trafficsync::makes() && trafficsync::parkedActive() && !carsTheirs()); }

// Once the world is up, and again with every clear (the generators; the sphere stays).
void emptyWorld() {
    if (g_empty.sphere < 0 && !g_empty.sphereBroken && !people() && !driving() && !parking()) {
        int id = -1;
        if (!vimp::gamehost::has_native({kInsertPopSphere})) {
            g_empty.sphereBroken = true;
            logf("population: _INSERT_POP_MULTIPLIER_SPHERE is not in this game: no population sphere");
        } else if (!guardedPopSphere(id)) {
            g_empty.sphereBroken = true;
            logf("population: _INSERT_POP_MULTIPLIER_SPHERE faulted (guarded): not called again");
        } else if (id < 0) {
            // The game gave no sphere (2026-12-15 log: "id -1" every minute, and people still everywhere). The hash
            // is GTA V's guess: the hash database names no such native in VI, and names another remove
            // (REMOVE_POP_MULTIPLIER_SPHERE 0x1ACBD22F4F52F0C1). Said once and not asked again; world_sweep_new
            // takes the people away instead.
            g_empty.sphereBroken = true;
            logf("population: the game made no population sphere (id %d): people are not stopped from spawning; "
                 "world_sweep and world_sweep_new remove them", id);
        } else {
            g_empty.sphere = id;
            logf("population: a population sphere over the whole map, no people and no traffic (id %d)", id);
        }
    }
    if (!g_empty.generatorsBroken) {
        if (parking()) {
            if (g_empty.said && vimp::gamehost::has_native({kGeneratorsInArea}) && guardedGenerators(true)) {
                g_empty.said = false;
                logf("population: parked cars are made: vehicle generators re-enabled");
            }
        } else if (!vimp::gamehost::has_native({kGeneratorsInArea})) {
            g_empty.generatorsBroken = true;
            logf("population: SET_ALL_VEHICLE_GENERATORS_ACTIVE_IN_AREA is not in this game: parked cars stay");
        } else if (!guardedGenerators(false)) {
            g_empty.generatorsBroken = true;
            logf("population: SET_ALL_VEHICLE_GENERATORS_ACTIVE_IN_AREA faulted (guarded): not called again");
        } else if (!g_empty.said) {
            g_empty.said = true;
            logf("population: the vehicle generators (parked cars) are off over the whole map (again with every clear)");
        }
    }
}

// Its name says for this frame, but the value stays (exe 1.0.2.1: a global at game+0xA4A7D1C that nothing puts back by
// itself, and the most the density of cars can be is that). So the 0 of a world with no traffic yet has to be taken back
// when there is some, or the streets stay nearly empty whatever density the server asks for.
bool guardedVehicleRange(float most) {
    __try {
        gta::invoke<void>(0xFA3FF61B2CBDA50Cull, most);  // SET_AMBIENT_VEHICLE_RANGE_MULTIPLIER_THIS_FRAME
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void clearAround(Ped me) {
    // The car we sit in is ours to keep.
    if (pedread::read(me, pedread::State::in_any_vehicle)) {
        Vehicle v = gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE);  // GET_VEHICLE_PED_IS_USING
        if (v.valid()) ENTITY::SET_ENTITY_AS_MISSION_ENTITY(v, TRUE, TRUE);
    }
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float p[3] = {at.x, at.y, at.z};
    bool ok = clearArea(p, 400.0f);
    if (g.roadsOff) guardedRoadsOff();  // again: a script may have turned it back on
    ++g.clears;
    if (!ok || g.clears <= 2) logf("population: cleared 400 m around us%s", ok ? "" : " (CLEAR_AREA failed, guarded)");
}

// The boats, police cars and trains the game sends out by itself: only in a traffic of our own (shared, the trains are
// trainsync.h's, and nobody shares the others).
void randoms(bool on) {
    gta::invoke<void>(0x817D5675EEA93911ull, on ? TRUE : FALSE);  // SET_RANDOM_TRAINS
    gta::invoke<void>(0xB1C924780BB2BB92ull, on ? TRUE : FALSE);  // SET_RANDOM_BOATS
    gta::invoke<void>(0xFDB2AC92EFD1974Dull, on ? TRUE : FALSE);  // SET_CREATE_RANDOM_COPS
}

// Every frame, from tick().
void step(Ped me, uint64_t now) {
    const bool wasTheirs = carsTheirs();
    theirsStep(now);
    if (carsTheirs() && !wasTheirs && !g_empty.generatorsBroken && vimp::gamehost::has_native({kGeneratorsInArea}) && guardedGenerators(false))
        g_empty.said = true;  // back on below, with parking()
    // None where another player's game fills the street around us: its copies are there (npcowner::yieldsAround).
    const float d = people() && !npcsync::yieldsAround() ? g_cfg.npcDensity : 0.0f;
    PED::SET_PED_DENSITY_MULTIPLIER_THIS_FRAME(d);
    PED::SET_SCENARIO_PED_DENSITY_MULTIPLIER_THIS_FRAME(d);
    gta::invoke<void>(0x1DF591DA54F2AAC0ull, d);  // _SET_WANDERING_PED_DENSITY_MULTIPLIER_THIS_FRAME (rage.tools)
    // People or traffic made: no population sphere (world_sweep and densities handle the rest).
    if ((people() || driving() || parking()) && g_empty.sphere >= 0) {
        bool ok = vimp::gamehost::has_native({kRemovePopSphere}) && guardedRemovePopSphere(g_empty.sphere);
        logf("population: people or traffic made: the population sphere %d %s", g_empty.sphere, ok ? "removed" : "could not be removed");
        g_empty.sphere = -1;
    }
    const bool driven = driving(), parked = parking();
    const float vd = driven ? g_cfg.trafficDensity : 0.0f, pd = parked ? g_cfg.trafficDensity : 0.0f;
    vimp::gamehost::set_vehicle_density_this_frame(vd, vd, pd);
    if (parked && g_empty.said && !g_empty.generatorsBroken && vimp::gamehost::has_native({kGeneratorsInArea}) &&
        guardedGenerators(true)) {
        g_empty.said = false;
        logf("population: parked cars are made: vehicle generators re-enabled");
    }
    if (driven && g.roadsOff) {
        g.roadsOff = false;
        logf("population: traffic is made: DISABLE_AMBIENT_ROAD_POPULATION(FALSE) %s",
             guardedRoads(false) ? "called" : "failed (guarded)");
    }
    static bool rangeOk = true, rangeZero = false;
    const bool none = !driven && !parked;
    if (rangeOk && (none || rangeZero)) {
        rangeOk = guardedVehicleRange(none ? 0.0f : 1.0f);
        if (!rangeOk) logf("population: SET_AMBIENT_VEHICLE_RANGE_MULTIPLIER_THIS_FRAME failed (guarded); not called again");
        else if (none != rangeZero) logf("population: the most cars the game may make: %s", none ? "none" : "its own again");
        rangeZero = none;
    }
    if (none) {
        // Not under another player's street: when they go ours parks cars again (see roadsMayGo).
        if (!g.roadsOff && !carsTheirs() && roadsMayGo(now)) {
            g.roadsOff = true;
            logf("population: DISABLE_AMBIENT_ROAD_POPULATION %s", guardedRoadsOff() ? "called" : "failed (guarded)");
        }
    }
    if (!g.started) {
        g.started = true;
        randoms(false);
        logf("population: players only, until a server says how many people and cars there are");
    }
    const bool own = trafficsync::local();
    if (own != g.ownTraffic) {
        g.ownTraffic = own;
        randoms(own);
    }
    const int how = (npcsync::local() ? 1 : npcsync::makes() ? 2 : 0) + 3 * (own ? 1 : trafficsync::makes() ? 2 : 0);
    if (how != g.howSaid) {
        static const char* const kHow[] = {"none", "of our own", "shared"};
        g.howSaid = how;
        logf("population: people %s (%g of 100), traffic %s (%g of 100)", kHow[how % 3], people() ? g_cfg.npcDensity * 100.0f : 0.0f,
             kHow[how / 3], own || trafficsync::makes() ? g_cfg.trafficDensity * 100.0f : 0.0f);
    }
    // The world is up: our ped exists, no loading screen, the screen faded in, for 3 s.
    bool up = me.valid() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE() && vimp::gamehost::GameCamera::is_screen_faded_in();
    if (!up) {
        g.upSince = 0;
        return;
    }
    if (!g.upSince) g.upSince = now;
    if (now - g.upSince < 3000) return;
    if (!g.lastClear || now - g.lastClear >= 60000) {
        count(me, g.lastClear ? "before clearing again" : "world up, before clearing");
        emptyWorld();
        if (!people() && !driving() && !parking()) clearAround(me);  // else those we made would go (world_sweep clears the rest)
        g.lastClear = g.lastCount = now;
        g.afterLogged = false;
        g.oneSecLogged = false;
    }
    if (!g.oneSecLogged && now - g.lastClear >= 1000) {
        g.oneSecLogged = true;
        count(me, "1 s after clearing");
    }
    if (!g.afterLogged && now - g.lastClear >= 10000) {
        g.afterLogged = true;
        count(me, "10 s after clearing");
    }
}

}  // namespace population
