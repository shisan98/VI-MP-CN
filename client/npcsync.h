// People of the game's own (NPCs) shared between players: what the people near me do, everyone near me sees.
//
// Each game makes its own people around its player, so before this every player saw others (or, with none made,
// nobody but each player's leftovers: 22 to 39 people within 150 m on 2026-12-12) and no two saw the same. FiveM
// (OneSync) does it with GTA Online's own network objects, which this game does not give us; the idea is the same:
// - Whose game makes a person drives it: it CLAIMs an ENTITY_PED entity for it, sends its model (APPEARANCE), its
//   pose (MOVE, kShareRate a second, or the server's vimp_npc_rate) and its death (HEALTH), and GONE when its game removes it or it is left behind.
// - Everyone else makes a copy (a mission entity, as a player's copy) and drives it with the same follow and gait
//   code as a player's copy. The server passes it to whoever is in range, as any entity.
// - Only with a server that answers blob HELLO_NPCS (vimp_worldsync on, with the traffic: trafficsync.h). With no
//   answer nobody has any of the game's own people (population.h). There is no client setting.
// What is shared: the people on foot within kShareRadius (120 m) of us, the nearest ones up to the server's
// limit (vimp_npc_max); not players, not our or anyone's copies, not people a script made (mission entities),
// people in a vehicle only when the others see it too (ours or shared traffic). The game makes people again
// (vimp_npc_dense of its usual number, so two players together do not see twice as many), and world_sweep deletes the
// people within kShareRadius that are not shared once we share all we may and another player is near (keepsMore):
// near us, everyone sees the same people. Further off, a game's own people stay its own (the game culls them anyway).
// Damage (with a server that says so: vimp_npc_damage on): a copy can be hurt. What our shot, blow or
// car takes from it is found the way a player copy's is (combat.h) and goes to the server as NPC_HIT;
// the server tells the person's owner (NPC_HURT), whose game hurts the person (APPLY_DAMAGE_TO_PED, from the copy of
// who did it, so it reacts to them), and its health (HEALTH node, 4 times a second at most) and death come back to
// every copy. vimp_npc_damage off, or an older server: copies stay invincible, as before.
// Clothes: the owner reads what each person it shares wears (the game's outfit
// capture, as for our own ped: outfitsync.h) once it has its entity, again every 15 s, and sends the list on the
// person's entity in the OUTFIT nodes when it changes; one person read every 100 ms at most. The others dress the
// copy in it as they dress a player's copy, after every player's copy that needs it. The server keeps the nodes as
// any entity's (nothing changed there).
// Where two players' areas meet, one game makes the people (npcowner.h): of the players who share people, the one
// with the lowest id whose keep range reaches a place. Ours there are dropped (GONE) and removed, the game's own new
// ones too (here and in clearworld.h's sweeps), and that player's copies are shown instead: two games used to show
// everyone twice (22 people within 150 m became 42 near a second player, 2026-12-16).
// Not yet: a push without damage happens only where it was done.
//
// Included inside vimp.cpp's namespace, after clearworld.h (its pool walk and references).
// The log: "npcs:" when the server says yes, then every 60 s how many we share and how many copies we show.
#pragma once
#include "npcowner.h"

namespace npcsync {

constexpr uint8_t KIND_HELLO_NPCS = 27;
constexpr uint8_t KIND_NPC_RELEASE = 44;
constexpr uint8_t NODE_NPC_REACT = 15;
constexpr uint8_t REACT_NONE = 0, REACT_FLINCH = 1, REACT_KNOCKDOWN = 2, REACT_HANDS_UP = 3, REACT_FLEE = 4, REACT_COWER = 5;
constexpr uint16_t kLocals = 0x4000;      // how many of those numbers there are: the traffic's begin at 0x5000 (trafficsync.h)
constexpr float kShareRadius = 120.0f;    // we share the people this near us (metres)
constexpr int kShareRate = 10;            // poses a second of each, when the server does not say (vimp_npc_rate)
constexpr int kShowMax = 255;             // the most copies of others' people we make
constexpr uint16_t kLocalBase = 0x1000;  // our people's CLAIM numbers: apart from our vehicles' (1..250)

struct Mine {
    Entity ref;
    uintptr_t ptr = 0;
    uint16_t net = 0;
    uint64_t model = 0;
    bool modelSent = false, deadSent = false;
    float prev[3] = {};
    uint64_t prevT = 0, lastMove = 0, claimedAt = 0;
    double nextMove = 0;  // when its next pose goes (syncrates::due)
    Pose sent;            // the pose last sent, when, and the one looked at after it (still: not sent, see poseGoes)
    Pose looked;
    uint64_t sentAt = 0, lookedAt = 0;
    int slower = 1;       // its poses go this many times slower: how far every other player is (npcowner::slower)
    int sentHealth = INT32_MIN;  // the HEALTH node last sent
    uint64_t healthAt = 0;
    uint16_t version[16] = {};   // each node's own version: our health traffic does not move pushNode's one counter
                                 // (shared by every node of ours; u16, compared with wraparound on the server)
    uint32_t outfitFold = 0;     // the clothes list last sent (0: none yet)
    std::vector<uint8_t> refsSent;  // the outfit asset references last sent (NODE_OUTFIT_REF; empty: none)
    uint64_t outfitAt = 0;       // when to read its clothes next
    int outfitFails = 0;
    uint8_t sentReact = 0;       // S9: last NODE_NPC_REACT sent
    uint16_t sentVehNet = 0;     // S12: last NODE_VEHICLE sent
    int8_t sentSeat = -2;
    uint64_t sentWeapon = 0;     // S18/S19: last NODE_WEAPON sent for armed/police NPCs
    uint64_t lastShotAt = 0;     // S18/S19: rate-limit EVENT_SHOOT per NPC
    speech::Watch speech;        // N11: the line it says
};

struct State {
    bool asked = false, active = false, damage = false, handover = false;  // damage: NPCS_DAMAGE, handover: NPCS_HANDOVER
    int max = 0;                      // the most we share: the server's limit (vimp_npc_max)
    std::map<uint16_t, Mine> mine;    // by CLAIM number
    std::unordered_map<uintptr_t, uint16_t> byPtr;
    std::unordered_map<uintptr_t, uint64_t> notOurs;  // a script's or in a vehicle: not looked at again until then
    uint16_t nextLocal = 0;
    uint64_t lastScan = 0, saidAt = 0;
    int lostGone = 0, lostFar = 0, lostCar = 0;  // ours dropped: the game took them back, out of our range, in a car not shared
    int claimed = 0, dropped = 0, deaths = 0, unanswered = 0;
    uint32_t hurts = 0, hurtsLost = 0, hurtsSet = 0;  // NPC_HURTs taken, for people no longer ours, set by hand
    // A person hurt in another game flinches here (ours when the hit comes, a copy when its health drops)
    std::map<uint16_t, int> copyHealth;  // each copy's health as its owner last sent it
    std::map<uint16_t, uint64_t> shielded;  // ours fought by another player's copy here: invincible until then
    int shields = 0;
    int reacted = 0, reactBroken = 0, fled = 0;
    uint64_t outfitReadAt = 0;
    int outfitsSent = 0, outfitsFailed = 0, refsSent = 0;
    // S9/S10/S11/S12/S18/S19 counters
    int reactSent = 0, reactApplied = 0, handoversIn = 0, handoversOut = 0, dedupAdopted = 0, inVehSeated = 0;
    int weaponsSent = 0, shotsSent = 0;
    // Where another game makes the people (npcowner.h).
    npcowner::Sharers sharers;
    std::vector<npcowner::Sharer> others;  // sharing players and where they are, every scan
    std::unordered_set<uint16_t> yieldSaid;
    float myPos[3] = {};  // where we were at the last scan
    std::vector<std::array<float, 3>> players;  // the other players we see, every scan
    double stretch = 1.0;                       // npcowner::stretch, every scan
    bool alone = true;    // no other player near enough to miss the people we do not share (npcowner::company)
    int yieldedOut = 0, yieldedDeleted = 0, yieldFailed = 0;
} g;

bool active() { return g.active; }
bool makes() { return g.active && g_cfg.npcDensity > 0.0f; }  // our game makes people to share (vimp_npc_dense)
bool local() { return !g.active && g_cfg.npcOwn && g_cfg.npcDensity > 0.0f; }  // it makes its own, nobody else's (vimp_worldsync off)
bool damage() { return active() && g.damage; }
constexpr uint8_t KIND_NPC_HIT = 28, KIND_NPC_HURT = 29;
bool shares(uintptr_t p) { return g.byPtr.count(p) != 0; }
std::vector<Entity> minePeople() {
    std::vector<Entity> all;
    for (const auto& [local, m] : g.mine) all.push_back(m.ref);
    return all;
}
bool full() { return static_cast<int>(g.mine.size()) >= g.max; }
float radius() { return kShareRadius; }
// The next CLAIM number none of ours has.
uint16_t freeLocal() {
    uint16_t local;
    do {
        local = static_cast<uint16_t>(kLocalBase + g.nextLocal);
        g.nextLocal = static_cast<uint16_t>((g.nextLocal + 1) % kLocals);
    } while (g.mine.count(local));
    return local;
}
// Whether the game's own people near us stay though we share no more: with nobody else there to see a different street,
// the server's limit (it is for the network) must not empty ours.
bool keepsMore() { return !full() || g.alone; }

// Who shares people, and where they are: a player who owns a shared person lately (an older game shares none).
void lookAtSharers(uint64_t now) {
    for (auto& [id, rm] : g_remotes)
        if (rm.kind == ENTITY_PED && !rm.left && rm.owner && static_cast<int>(rm.owner) != g_myId) g.sharers.saw(rm.owner, now);
    g.sharers.forget(now);
    g.others.clear();
    g.alone = true;
    g.players.clear();
    for (auto& [id, rm] : g_remotes) {
        if (rm.kind != ENTITY_PLAYER || id == kMirrorId || rm.stale || rm.samples.empty()) continue;
        const float* at = rm.samples.back().second.pos;
        g.players.push_back({at[0], at[1], at[2]});
        if (npcowner::company(g.myPos, rm.samples.back().second.pos, radius())) g.alone = false;
        if (!g.sharers.is(id, now)) continue;
        npcowner::Sharer s;
        s.id = id;
        std::memcpy(s.pos, rm.samples.back().second.pos, sizeof s.pos);
        g.others.push_back(s);
        if (static_cast<int>(id) < g_myId && g.yieldSaid.insert(id).second)
            logf("npcs: player %u shares people too and has the lower id: where its area meets ours, its game makes the "
                 "people and ours are removed", id);
    }
}

// Whether the people at a place are another game's to make (npcowner.h).
bool yieldsAt(float x, float y, float z) {
    if (!active()) return false;
    const float at[3] = {x, y, z};
    return npcowner::yields(g_myId, g.myPos, at, g.others, radius());
}

// Whether all the street around us is another game's to fill: ours makes nobody (population.h).
bool yieldsAround() { return active() && npcowner::yieldsAround(g_myId, g.myPos, g.others, radius()); }

// A node of one of our people, versioned per person and node (see Mine::version).
void node(Mine& m, uint8_t kind, const std::vector<uint8_t>& data) {
    Item it;
    it.kind = ITEM_NODE;
    it.net = m.net;
    it.node = kind;
    it.version = ++m.version[kind & 15];
    it.data = data;
    g_relSend.push(it);
}

void gone(uint16_t net) {
    if (!net) return;
    Item it;
    it.kind = ITEM_GONE;
    it.net = net;
    g_relSend.push(it);
}

void drop(std::map<uint16_t, Mine>::iterator it, bool releaseHandover = false) {
    if (it->second.net && g.shielded.erase(it->second.net) && ENTITY::DOES_ENTITY_EXIST(it->second.ref))
        ENTITY::SET_ENTITY_INVINCIBLE(it->second.ref, FALSE);
    if (releaseHandover && it->second.net && g.handover) {
        std::vector<uint8_t> b(2);
        std::memcpy(b.data(), &it->second.net, 2);
        sendBlob(KIND_NPC_RELEASE, b);
        ++g.handoversOut;
    } else {
        gone(it->second.net);
    }
    g.byPtr.erase(it->second.ptr);
    g.mine.erase(it);
    ++g.dropped;
}

// After WELCOME: a new session, nothing of ours is known to it.
void hello() {
    g.shielded.clear();
    g.mine.clear();
    g.byPtr.clear();
    g.notOurs.clear();
    for (auto& [id, rm] : g_remotes) rm.npcReaction = REACT_NONE;
    g.sharers = npcowner::Sharers{};
    g.others.clear();
    g.yieldSaid.clear();
    g.active = false;
    g.damage = false;
    g.handover = false;
    g.asked = true;
    sendBlob(KIND_HELLO_NPCS, {});
}

// The latest reaction is state, not an event: apply it on change, or once on a newly made/adopted copy.
void applyReact(Remote& rm) {
    const uint8_t reactKind = rm.npcReaction;
    if (!reactKind || rm.left || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) return;
    Ped p = rm.ped;
    __try {
        if (reactKind == REACT_FLEE) {
            Vector3 at = ENTITY::GET_ENTITY_COORDS(p, FALSE);
            gta::invoke<void>(0x40B49B1BA7BD7DB7ull, p, at, 0, 5000);  // TASK_FLEE_COORD
            ++g.reactApplied;
        } else if (reactKind == REACT_COWER) {
            gta::invoke<void>(0x716F71EAC14E0161ull, p, 4000, Entity{}, 0);  // TASK_COWER
            ++g.reactApplied;
        } else if (reactKind == REACT_HANDS_UP) {
            gta::invoke<void>(0x865806EF0D154CE6ull, p, 4000, Entity{}, -1, 0);  // TASK_HANDS_UP
            ++g.reactApplied;
        } else if (reactKind == REACT_KNOCKDOWN) {
            gta::invoke<void>(0xA95AB1D54ED7C88Full, p, TRUE);  // SET_PED_CAN_RAGDOLL
            ++g.reactApplied;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
}

void onReactNode(uint16_t net, const std::vector<uint8_t>& d) {
    if (d.size() < 7 || d[0] > REACT_COWER) return;
    auto it = g_remotes.find(net);
    if (it == g_remotes.end()) return;  // ENTITY precedes its baseline nodes
    Remote& rm = it->second;
    if (rm.kind != ENTITY_PED || rm.left || rm.npcReaction == d[0]) return;
    rm.npcReaction = d[0];
    applyReact(rm);
}

// S10: KIND_OWNER for an ENTITY_PED handed to us (promote copy -> Mine) or away from us.
bool onOwner(uint16_t net, uint16_t owner) {
    if (static_cast<int>(owner) == g_myId) {
        if (!g.handover) return false;
        auto it = g_remotes.find(net);
        if (it == g_remotes.end() || it->second.kind != ENTITY_PED || !it->second.spawned || !ENTITY::DOES_ENTITY_EXIST(it->second.ped))
            return false;
        uintptr_t ptr = resolveEntity(&it->second.ped);
        if (!ptr || g.byPtr.count(ptr)) return true;
        const uint16_t local = freeLocal();
        Mine& m = g.mine[local];
        m.ref = it->second.ped;
        m.ptr = ptr;
        m.net = net;
        m.model = it->second.model;
        m.modelSent = true;
        m.claimedAt = nowMs();
        ENTITY::SET_ENTITY_INVINCIBLE(m.ref, FALSE);
        g.byPtr[ptr] = local;
        g_remotes.erase(it);  // prevent trySpawn from creating a duplicate copy
        ++g.handoversIn;
        logf("npcs: took over person %u seamlessly (handover)", net);
        return true;
    }
    for (auto it = g.mine.begin(); it != g.mine.end(); ++it) {
        if (it->second.net == net) {
            if (ENTITY::DOES_ENTITY_EXIST(it->second.ref)) {
                uint64_t now = nowMs();
                Remote& rm = g_remotes[net];
                rm.kind = ENTITY_PED;
                rm.owner = owner;
                rm.ped = it->second.ref;
                rm.spawned = true;
                rm.model = rm.spawnedModel = it->second.model;
                rm.haveInfo = true;
                rm.left = false;
                if (rm.name.empty()) rm.name = "npc";
                rm.firstSeen = rm.lastSeen = now;
            }
            g.byPtr.erase(it->second.ptr);
            g.mine.erase(it);
            ++g.handoversOut;
            return true;
        }
    }
    return false;
}

bool guardedMission(Entity e, bool& mission, bool& player);

inline bool guardedReactCheck(Ped ref, uint8_t& rk) {
    __try {
        if (gta::invoke<BOOL>(0xA7E3A4AAB81B1688ull, ref)) rk = REACT_KNOCKDOWN;       // IS_PED_RAGDOLL
        else if (gta::invoke<BOOL>(0xC7E07B7D44331FF4ull, ref)) rk = REACT_FLEE;       // IS_PED_FLEEING
        else rk = REACT_NONE;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool guardedVehOfPed(Ped ref, Vehicle& v) {
    __try {
        v = gta::invoke<Entity>(0xE5D157829F6B52FEull, ref, FALSE);  // GET_VEHICLE_PED_IS_USING
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// In a vehicle the others do not see: not shared, as its copy would ride the
// air where the others have no car.
inline bool ridesUnshared(Ped ref) {
    if (!pedread::read(ref, pedread::State::in_any_vehicle)) return false;
    Vehicle v;
    if (!guardedVehOfPed(ref, v)) return true;
    bool shared = false;
    sharedVehicleNet(v, shared);
    return !shared;
}

inline bool guardedPedShooting(Ped ref, bool& shooting) {
    __try {
        shooting = gta::invoke<BOOL>(0x32F80E5ECB9E97D7ull, ref) != 0;  // IS_PED_SHOOTING
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// Where one of our people shoots: at whom the game says they fight.
void shotGoes(Ped p, const float from[3], float heading, float at[3]) {
    static bool broken = false;
    float target[3];
    bool named = false;
    if (!broken) {
        __try {
            const auto t = vimp::gamehost::ped::current_target({p.a, p.b});
            const Entity e{t.first, t.second};
            if (e.valid() && ENTITY::DOES_ENTITY_EXIST(e)) {
                const Vector3 c = ENTITY::GET_ENTITY_COORDS(e, FALSE);
                target[0] = c.x, target[1] = c.y, target[2] = c.z;
                named = true;
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { broken = true; }
        if (broken) logf("npcs: GET_CURRENT_TARGET_FOR_PED faulted (guarded): people's shots go the way they face");
    }
    combat::personShotAt(from, heading, named ? target : nullptr, at);
}

// S11: Before spawning a new NPC copy, look for an unshared ambient ped of the same model within 2.5 m to adopt.
bool adoptAmbient(const Remote& rm, Ped& out) {
    if (rm.kind != ENTITY_PED || !rm.model || population::g.posAt < 0 || rm.samples.empty()) return false;
    const Pose& p = rm.samples.back().second;
    const float r2 = 2.5f * 2.5f;
    for (uintptr_t ptr : poolEntries(3, 4096)) {
        if (g.byPtr.count(ptr)) continue;
        float x = 0, y = 0, z = 0;
        if (!clearworld::personPos(ptr, x, y, z)) continue;
        float d2 = (x - p.pos[0]) * (x - p.pos[0]) + (y - p.pos[1]) * (y - p.pos[1]) + (z - p.pos[2]) * (z - p.pos[2]);
        if (d2 > r2) continue;
        Entity ref;
        if (!clearworld::refOf(ptr, ref) || !ENTITY::DOES_ENTITY_EXIST(ref)) continue;
        if (modelOf(ref) != rm.model) continue;
        bool mission = false, player = false;
        if (!guardedMission(ref, mission, player) || mission || player || ENTITY::IS_ENTITY_DEAD(ref)) continue;
        ENTITY::SET_ENTITY_AS_MISSION_ENTITY(ref, TRUE, TRUE);
        out = ref;
        ++g.dedupAdopted;
        return true;
    }
    return false;
}

void onHurt(const std::vector<uint8_t>& b);

bool onBlob(uint8_t kind, const std::vector<uint8_t>& b) {
    if (kind == KIND_NPC_HURT) {
        onHurt(b);
        return true;
    }
    if (kind != KIND_HELLO_NPCS) return false;
    int server = b.empty() ? 24 : b[0];
    g.max = server;
    g.active = g.asked && g.max > 0;
    g.damage = b.size() >= 2 && (b[1] & 1);
    g.handover = b.size() >= 2 && (b[1] & 2);
    logf("npcs: hits on people %s", !g.damage ? "are not passed by this server: copies stay invincible"
                                    : "go to their owner (copies can be hurt)");
    for (auto& [id, rm] : g_remotes) csync::tame(id, rm);
    logf("npcs: the server shares the game's own people (up to %d a player): we share the nearest %d on foot within %.0f m, "
         "%d times a second, and show the others' (up to %d copies)",
         server, g.max, kShareRadius, kShareRate, kShowMax);
    return true;
}

// ENTITY for one of our CLAIMs. false: not one of ours (a vehicle's).
bool onEntity(uint16_t net, uint16_t local) {
    if (local < kLocalBase) return false;
    auto it = g.mine.find(local);
    if (it == g.mine.end()) {
        gone(net);  // dropped before the server answered
        return true;
    }
    it->second.net = net;
    return true;
}

bool guardedMission(Entity e, bool& mission, bool& player) {
    __try {
        mission = gta::invoke<BOOL>(0xB24B442EEC7E6F09ull, e) != 0;  // IS_ENTITY_A_MISSION_ENTITY
        player = gta::invoke<BOOL>(0x73934974EDACB3CBull, e) != 0;   // IS_PED_A_PLAYER
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void sendPose(const Mine& m, const Pose& p, uint64_t at) {
    Writer w(MOVE);
    w.put<uint16_t>(m.net);
    w.put<uint32_t>(++g_seq);
    const uint32_t sentT = sharedNow(at);
    w.put<uint32_t>(sentT);
    w.pose(p);
    sendMsg(w);
    standin::Kept k{p, sentT, at};
    k.fresh = standin::kCrowdFreshMs;
    g_standIn.sent(m.net, k);  // said again while our game stands, or everyone here goes from the others' streets
}

// A person standing or sitting still is said once a second, not kShareRate times: much of a street does. When it moves
// again the last still pose goes first, or its copies would slide from a second ago.
constexpr uint64_t kStillMs = 1000;
void poseGoes(Mine& m, const Pose& p, uint64_t now) {
    auto same = [](const Pose& a, const Pose& b) {
        const float dx = a.pos[0] - b.pos[0], dy = a.pos[1] - b.pos[1], dz = a.pos[2] - b.pos[2];
        return a.flags == b.flags && dx * dx + dy * dy + dz * dz < 0.03f * 0.03f && std::fabs(a.heading - b.heading) < 0.03f;
    };
    if (m.sentAt && same(m.sent, p) && now - m.sentAt < kStillMs) {
        m.looked = p;
        m.lookedAt = now;
        return;
    }
    if (m.lookedAt > m.sentAt && !same(m.sent, p)) sendPose(m, m.looked, m.lookedAt);
    sendPose(m, p, now);
    m.sent = p;
    m.sentAt = now;
}

// Four times a second: which people we share.
void scan(Ped me, uint64_t now) {
    if (population::g.posAt == -1) population::findPos(me);
    if (population::g.posAt < 0) return;
    lookAtSharers(now);
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    g.myPos[0] = at.x;
    g.myPos[1] = at.y;
    g.myPos[2] = at.z;
    float r2 = kShareRadius * kShareRadius, out2 = (kShareRadius + 20) * (kShareRadius + 20);
    // Ours that are gone, another entity now, or left behind.
    double asked = 0;  // poses a second
    for (auto it = g.mine.begin(); it != g.mine.end();) {
        Mine& m = it->second;
        float x = 0, y = 0, z = 0;
        bool same = resolveEntity(&m.ref) == m.ptr && ENTITY::DOES_ENTITY_EXIST(m.ref);
        bool inReach = same && clearworld::personPos(m.ptr, x, y, z) &&
                    (x - at.x) * (x - at.x) + (y - at.y) * (y - at.y) + (z - at.z) * (z - at.z) <= out2;
        if (inReach && yieldsAt(x, y, z)) {  // another game makes the people here: ours goes, its copy stays
            Entity ref = m.ref;
            drop(it++);
            ++g.yieldedOut;
            if (!clearworld::guardedDelete(ref, false)) ++g.yieldFailed;
            continue;
        }
        bool inCar = same && ridesUnshared(m.ref);
        // A CLAIM the server never answered (past its limit, say): its place is freed.
        bool unanswered = !m.net && now - m.claimedAt > 10000;
        if (unanswered && g.unanswered++ < 3) logf("npcs: a person's CLAIM got no answer in 10 s: dropped");
        if (!same || !inReach || inCar || unanswered) {
            if (!unanswered) ++(!same ? g.lostGone : !inReach ? g.lostFar : g.lostCar);
            drop(it++, same && !inReach && !unanswered);
            continue;
        }
        float nearest = std::numeric_limits<float>::infinity();
        for (const auto& p : g.players)
            nearest = std::min(nearest, (x - p[0]) * (x - p[0]) + (y - p[1]) * (y - p[1]) + (z - p[2]) * (z - p[2]));
        m.slower = g.alone ? 5 : npcowner::slower(nearest);
        asked += 1000.0 / (g_rates.everyMs(syncrates::kNpc, kShareRate) * m.slower);
        ++it;
    }
    g.stretch = npcowner::stretch(asked);
    // Not ours to share: us, the copies we show, people whose pointer is a script's or in a car (for 5 s).
    std::unordered_set<uintptr_t> skip;
    if (uintptr_t p = resolveEntity(&me)) skip.insert(p);
    for (auto& [id, rm] : g_remotes)
        if (rm.spawned && rm.ped.valid())
            if (uintptr_t p = resolveEntity(&rm.ped)) skip.insert(p);
    for (auto it = g.notOurs.begin(); it != g.notOurs.end();) {
        if (now >= it->second) it = g.notOurs.erase(it);
        else ++it;
    }
    struct Near {
        float d2;
        uintptr_t p;
        float pos[3];
    };
    std::vector<Near> close;
    for (uintptr_t p : poolEntries(3, 8192)) {
        if (skip.count(p) || g.byPtr.count(p) || g.notOurs.count(p) || clearworld::stillNew(p)) continue;
        float x = 0, y = 0, z = 0;
        if (!clearworld::personPos(p, x, y, z)) continue;
        float d2 = (x - at.x) * (x - at.x) + (y - at.y) * (y - at.y) + (z - at.z) * (z - at.z);
        if (d2 <= r2) close.push_back({d2, p, {x, y, z}});
    }
    std::sort(close.begin(), close.end(), [](const Near& a, const Near& b) { return a.d2 < b.d2; });
    constexpr int kYieldDeletes = 16;  // the game's own people removed a scan where another game makes them
    int deletes = 0, claims = 0;
    for (const Near& n : close) {
        uintptr_t p = n.p;
        bool yield = yieldsAt(n.pos[0], n.pos[1], n.pos[2]);
        if (yield ? deletes >= kYieldDeletes : full() || claims >= npcowner::kClaimsALook) continue;
        Entity ref;
        if (!clearworld::refOf(p, ref)) continue;
        // vimp_npc_density 0: only who sits in the traffic (ridesUnshared), nobody on foot.
        if (!yield && !makes() && !pedread::read(ref, pedread::State::in_any_vehicle)) continue;
        bool mission = false, player = false;
        if (ridesUnshared(ref)) {  // looked at again soon: its car may be shared by then (trafficsync.h)
            g.notOurs[p] = now + 1000;
            continue;
        }
        if (!guardedMission(ref, mission, player) || mission || player || ENTITY::IS_ENTITY_DEAD(ref)) {
            g.notOurs[p] = now + 5000;
            continue;
        }
        if (yield) {  // the game's own person where another game makes the people: its copy is there instead
            ++deletes;
            if (clearworld::guardedDelete(ref, false) && !ENTITY::DOES_ENTITY_EXIST(ref)) ++g.yieldedDeleted;
            else {
                ++g.yieldFailed;
                g.notOurs[p] = now + 5000;
            }
            continue;
        }
        ++claims;
        const uint16_t local = freeLocal();
        Mine& m = g.mine[local];
        m.ref = ref;
        m.ptr = p;
        m.model = modelOf(ref);
        m.claimedAt = now;
        g.byPtr[p] = local;
        ++g.claimed;
        Item c;
        c.kind = ITEM_CLAIM;
        c.local = local;
        c.entityKind = ENTITY_PED;
        g_relSend.push(c);
    }
}

// world_sweep_new (clearworld.h): a person the game just made stays while we can still share it, and farther off than
// kShareRadius (it may walk in; the 2 s world sweep leaves those too), unless another game makes the people there.
bool keepsNew(uintptr_t p, Ped me) {
    if (!makes() || population::g.posAt < 0) return false;
    float x = 0, y = 0, z = 0;
    if (!clearworld::personPos(p, x, y, z)) return false;
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float d2 = (x - at.x) * (x - at.x) + (y - at.y) * (y - at.y) + (z - at.z) * (z - at.z);
    return (d2 > radius() * radius() || keepsMore()) && !yieldsAt(x, y, z);
}

// Every pass, from tick().
void copiesReact(uint64_t now);

uint16_t netOf(Entity e) {
    if (!e.valid()) return 0;
    for (auto& [local, m] : g.mine)
        if (m.net && m.ref == e) return m.net;
    return 0;
}
Entity refOf(uint16_t net) {
    if (!net) return Entity{};
    for (auto& [local, m] : g.mine)
        if (m.net == net && ENTITY::DOES_ENTITY_EXIST(m.ref)) return m.ref;
    return Entity{};
}
// Another player's copy fights a person here with the game's fighting AI (one of ours, or a copy of a
// third player's), so its blows show; they would hurt the person a second time (the real ones come as NPC_HURT, and
// its owner's health after), so it is invincible while the fight lasts.
Entity personOf(uint16_t net) {
    Entity p = refOf(net);
    if (p.valid()) return p;
    auto r = g_remotes.find(net);
    if (r != g_remotes.end() && r->second.kind == ENTITY_PED && r->second.spawned && ENTITY::DOES_ENTITY_EXIST(r->second.ped))
        return r->second.ped;
    return Entity{};
}
void shield(uint16_t net, uint64_t until) {
    Entity p = personOf(net);
    if (!p.valid()) return;
    auto it = g.shielded.find(net);
    if (it == g.shielded.end()) {
        ENTITY::SET_ENTITY_INVINCIBLE(p, TRUE);
        if (csync::often(++g.shields))
            logf("npcs: person %u is fought by another player's copy here: shielded from its blows (theirs come through the server; %d so far)", net,
                 g.shields);
    }
    g.shielded[net] = until;
}
void unshield(uint64_t now, bool all) {
    for (auto it = g.shielded.begin(); it != g.shielded.end();) {
        if (!all && now < it->second) {
            ++it;
            continue;
        }
        Entity p = personOf(it->first);
        if (p.valid() && !ENTITY::IS_ENTITY_DEAD(p)) ENTITY::SET_ENTITY_INVINCIBLE(p, FALSE);
        it = g.shielded.erase(it);
    }
}

void step(Ped me, uint64_t now) {
    if (!active() || g_myId < 0 || !me.valid()) return;
    if (now - g.lastScan >= 250) {
        g.lastScan = now;
        scan(me, now);
    }
    copiesReact(now);
    unshield(now, false);
    // The server's rate (vimp_npc_rate, vimp_sync_hz), else kShareRate.
    double every = g_rates.everyMs(syncrates::kNpc, kShareRate);
    for (auto& [local, m] : g.mine) {
        if (!m.net || now < m.nextMove) continue;
        if (!ENTITY::DOES_ENTITY_EXIST(m.ref)) continue;  // the next scan drops it
        syncrates::due(m.nextMove, now, every * m.slower * g.stretch);
        m.lastMove = now;
        if (!m.modelSent) {
            std::vector<uint8_t> d(16, 0);
            std::memcpy(d.data(), &m.model, 8);
            node(m, NODE_APPEARANCE, d);
            m.modelSent = true;
        }
        // Its health: a death at once, a change at most 4 times a second (the copies follow it, combat.h).
        bool dead = ENTITY::IS_ENTITY_DEAD(m.ref) != 0;
        int health = dead ? 0 : ENTITY::GET_ENTITY_HEALTH(m.ref);
        if (dead && !m.deadSent) ++g.deaths;
        if ((dead && !m.deadSent) || (health != m.sentHealth && now - m.healthAt >= 250)) {
            int16_t h = static_cast<int16_t>(std::max(0, std::min(health, 32767)));
            std::vector<uint8_t> d(3);
            std::memcpy(d.data(), &h, 2);
            d[2] = dead ? 1 : 0;
            node(m, NODE_HEALTH, d);
            m.sentHealth = health;
            m.healthAt = now;
            m.deadSent = dead;
        }
        Vector3 c = ENTITY::GET_ENTITY_COORDS(m.ref, FALSE);
        Pose p;
        p.pos[0] = c.x;
        p.pos[1] = c.y;
        p.pos[2] = c.z;
        p.heading = ENTITY::GET_ENTITY_HEADING(m.ref);
        if (m.prevT && now > m.prevT) {
            float dt = static_cast<float>(now - m.prevT) / 1000.0f;
            for (int k = 0; k < 3; ++k) p.vel[k] = (p.pos[k] - m.prev[k]) / dt;
            if (p.vel[0] * p.vel[0] + p.vel[1] * p.vel[1] > 50.f * 50.f) p.vel[0] = p.vel[1] = p.vel[2] = 0;  // a jump in place
        }
        std::memcpy(m.prev, p.pos, sizeof m.prev);
        m.prevT = now;
        p.flags = stateFlags(m.ref);
        // S9: detect NPC reaction state (knockdown / fleeing) and send NODE_NPC_REACT when changed.
        uint8_t rk = REACT_NONE;
        guardedReactCheck(m.ref, rk);
        if (rk != m.sentReact) {
            m.sentReact = rk;
            std::vector<uint8_t> rd(7, 0);
            rd[0] = rk;
            uint32_t ts = sharedNow(now);
            std::memcpy(rd.data() + 3, &ts, 4);
            node(m, NODE_NPC_REACT, rd);
            ++g.reactSent;
        }
        // S12: if NPC is inside a shared vehicle, send NODE_VEHICLE.
        uint16_t vnet = 0;
        int8_t seat = -1;
        if (pedread::read(m.ref, pedread::State::in_any_vehicle)) {
            // Its car: a player's, shared traffic or a remote's copy (0 while its CLAIM has no answer), and the
            // seat it sits in (it was always sent as the driver).
            Vehicle v;
            bool shared = false;
            if (guardedVehOfPed(m.ref, v)) vnet = sharedVehicleNet(v, shared);
            if (vnet) {
                for (int s = -1; s < 15; ++s)
                    if (pedInSeat(v, s) == m.ref) {
                        seat = static_cast<int8_t>(s);
                        break;
                    }
            }
        }
        if (vnet != m.sentVehNet || seat != m.sentSeat) {
            m.sentVehNet = vnet;
            m.sentSeat = seat;
            std::vector<uint8_t> vd(3);
            std::memcpy(vd.data(), &vnet, 2);
            vd[2] = static_cast<uint8_t>(seat);
            node(m, NODE_VEHICLE, vd);
            if (vnet) ++g.inVehSeated;
        }
        // S18/S19: armed & police NPCs — sync held weapon (NODE_WEAPON) and firing (EVENT_SHOOT).
        if (!dead) {
            uint64_t w = currentWeapon(m.ref);
            if (w != m.sentWeapon) {
                m.sentWeapon = w;
                std::vector<uint8_t> wd(9, 0);
                std::memcpy(wd.data(), &w, 8);
                node(m, NODE_WEAPON, wd);
                ++g.weaponsSent;
            }
            bool shooting = false;
            if (w && now - m.lastShotAt >= 100 && guardedPedShooting(m.ref, shooting) && shooting) {
                m.lastShotAt = now;
                float aim[3];
                shotGoes(m.ref, p.pos, p.heading, aim);
                Item ev;
                ev.kind = ITEM_EVENT;
                ev.net = m.net;
                ev.t = sharedNow(now);
                ev.event = EVENT_SHOOT;
                ev.data.resize(12);
                std::memcpy(ev.data.data(), aim, 12);
                g_relSend.push(ev);
                ++g.shotsSent;
            }
            speechsync::person(m.net, m.ref, m.speech, now);
        }
        poseGoes(m, p, now);
    }
    // Clothes: one person read at most every 100 ms; each again 15 s later, or 3 s after a failed read (3 at most).
    if (osync::on() && now - g.outfitReadAt >= 100) {
        for (auto& [local, m] : g.mine) {
            if (!m.net || now < m.outfitAt || m.outfitFails >= 3 || !ENTITY::DOES_ENTITY_EXIST(m.ref)) continue;
            g.outfitReadAt = now;
            outfit::List l;
            outfit::Refs refs;
            bool read = osync::wearsRefs(m.ref, l, refs);
            refs = outfit::keepPlausible(refs);
            // An empty list counts as unreadable: sent, it would strip the copies (12-12 test of 0.2.8-beta.1). The
            // assets it was dressed from still go (npc_outfit_ref): they dress a copy whole.
            if (!read || (l.empty() && refs.empty())) {
                m.outfitAt = now + 3000;
                if (++m.outfitFails == 3) ++g.outfitsFailed;
                break;
            }
            m.outfitFails = 0;
            m.outfitAt = now + 15000;
            if (!refs.empty()) {
                std::vector<uint8_t> d = outfit::packRefs(refs);
                if (d != m.refsSent) {
                    node(m, outfit::NODE_OUTFIT_REF, d);
                    m.refsSent = std::move(d);
                    ++g.refsSent;
                }
            }
            if (l.empty()) break;
            if (l.size() > static_cast<size_t>(outfit::kMax)) l.resize(outfit::kMax);
            uint32_t f = outfit::fold(l);
            if (f != m.outfitFold) {
                auto parts = outfit::pack(l);
                for (size_t i = 0; i < parts.size(); ++i)
                    node(m, static_cast<uint8_t>(outfit::NODE_OUTFIT + i), parts[i]);
                m.outfitFold = f;
                ++g.outfitsSent;
            }
            break;
        }
    }
    if (!g.saidAt) g.saidAt = now;
    if (now - g.saidAt >= 60000) {
        int copies = 0, waiting = 0;
        for (auto& [id, rm] : g_remotes)
            if (rm.kind == ENTITY_PED && !rm.left) ++(rm.spawned ? copies : waiting);
        logf("npcs: we share %zu (%d claimed, %d dropped, %d died in the last %llu s; clothes sent %d, assets sent %d, unreadable "
             "%d; react tx %d rx %d, handover in %d out %d, dedup %d, inVeh %d, combat w=%d s=%d); %d copies of others' shown, %d waiting; copies dressed from assets %d, not %d",
             g.mine.size(), g.claimed, g.dropped, g.deaths, (unsigned long long)((now - g.saidAt) / 1000), g.outfitsSent, g.refsSent,
             g.outfitsFailed, g.reactSent, g.reactApplied, g.handoversIn, g.handoversOut, g.dedupAdopted, g.inVehSeated,
             g.weaponsSent, g.shotsSent, copies, waiting, osync::g_refsApplied, osync::g_refsFailed);
        if (g.lostGone || g.lostFar || g.lostCar)
            logf("npcs: ours that went: %d taken back by the game, %d out of our range, %d in a car not shared", g.lostGone, g.lostFar,
                 g.lostCar);
        g.lostGone = g.lostFar = g.lostCar = 0;
        if (g.yieldedOut || g.yieldedDeleted || g.yieldFailed)
            logf("npcs: where a lower id makes the people: %d of ours dropped, %d of the game's own removed, %d not removed "
                 "(%zu sharing players near)", g.yieldedOut, g.yieldedDeleted, g.yieldFailed, g.others.size());
        g.saidAt = now;
        g.claimed = g.dropped = g.deaths = g.outfitsSent = g.outfitsFailed = g.refsSent = 0;
        g.yieldedOut = g.yieldedDeleted = g.yieldFailed = 0;
    }
}

// The hit is seen where it did not happen. In the 12-12 test the hits went through (health and death),
// but a person hurt by another player only lost health here, no reaction, until it fell dead. The game's flinch
// (_TOGGLE_PLAYER_PED_FLINCH, from where who hit stands when we know it) is played on our person when NPC_HURT comes,
// and on a copy when its owner's health for it drops (not on a copy we hit ourselves: the game made it react already).
// Guarded: a fault turns it off.
// It is the players' copies' own flinch (csync::flinch): its Vector3 is the place the hit came from. A direction was given
// here before, which the game took as a place by the middle of the map: every person flinched from there.
void react(Ped p, const Vector3* from) {
    if (g.reactBroken || !p.valid() || !ENTITY::DOES_ENTITY_EXIST(p) || ENTITY::IS_ENTITY_DEAD(p)) return;
    if (!vimp::gamehost::has_native({csync::kFlinch})) {
        g.reactBroken = 1;
        logf("npcs: _TOGGLE_PLAYER_PED_FLINCH is not in this game: hits on people are not shown where they did not happen");
        return;
    }
    if (!csync::flinch(p, ENTITY::GET_ENTITY_COORDS(p, FALSE), from)) {
        g.reactBroken = 2;
        logf("npcs: _TOGGLE_PLAYER_PED_FLINCH faulted (guarded): hits on people are no longer shown where they did not happen");
        return;
    }
    if (csync::often(++g.reacted)) logf("npcs: a person hurt in another game flinches here (%d so far)", g.reacted);
}

// A copy whose owner's health dropped: hurt there (by its owner or another player), shown here.
void copiesReact(uint64_t now) {
    for (auto it = g.copyHealth.begin(); it != g.copyHealth.end();) {
        auto r = g_remotes.find(it->first);
        if (r == g_remotes.end() || r->second.kind != ENTITY_PED) it = g.copyHealth.erase(it);
        else ++it;
    }
    for (auto& [id, rm] : g_remotes) {
        if (rm.kind != ENTITY_PED || !rm.haveHealth) continue;
        auto h = g.copyHealth.find(id);
        int before = h == g.copyHealth.end() ? rm.health : h->second;
        g.copyHealth[id] = rm.health;
        if (rm.health >= before || rm.dead || !rm.spawned) continue;
        auto ours = csync::g_npcHitAt.find(id);
        if (ours != csync::g_npcHitAt.end() && now - ours->second < 1500) continue;
        react(rm.ped, nullptr);
    }
}

// Damage alone frightens nobody: a person sitting, leaning or chatting (a scenario) hurt this way went on as if nothing
// had happened, and the flinch does not show on them either (tried in the game). So one of our people hurt in another
// game runs from who did it, as the arguments 18, 0 of the game's own scripts have it, and the others see them flee
// (NODE_NPC_REACT). Not an animal, nor one who is armed, fighting, fleeing already or in a vehicle: these flinch.
// 1: told to flee, 0: left alone, -1: faulted.
int fleeFrom(Ped p, Entity by) {
    __try {
        if (!PED::IS_PED_HUMAN(p) || arm::normalize(currentWeapon(p))) return 0;
        if (pedread::read(p, pedread::State::in_any_vehicle) || PED::IS_PED_FLEEING(p) || PED::IS_PED_IN_COMBAT(p, Entity{})) return 0;
        TASK::TASK_FLEE_PED(p, by, 18, 0);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

// NPC_HURT: someone hurt the copy of one of our people; our game hurts the person, from the copy of who did it.
bool guardedHurt(Ped p, int dmg, Entity by, Hash w) {
    __try {
        PED::APPLY_DAMAGE_TO_PED(p, dmg, -1, by, TRUE, w);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void onHurt(const std::vector<uint8_t>& b) {
    if (b.size() < 14) return;
    uint16_t npc, from, dmg;
    uint64_t weapon;
    std::memcpy(&npc, b.data(), 2);
    std::memcpy(&from, b.data() + 2, 2);
    std::memcpy(&dmg, b.data() + 4, 2);
    std::memcpy(&weapon, b.data() + 6, 8);
    ++g.hurts;
    Mine* m = nullptr;
    for (auto& [local, x] : g.mine)
        if (x.net == npc) m = &x;
    if (!m || !ENTITY::DOES_ENTITY_EXIST(m->ref) || ENTITY::IS_ENTITY_DEAD(m->ref)) {
        if (csync::often(++g.hurtsLost)) logf("npcs: person %u hurt by player %u (%u damage): not ours now, or dead (%u so far)", npc, from, dmg, g.hurtsLost);
        return;
    }
    gevents::g_people.hurt({m->ref.a, m->ref.b}, from, static_cast<uint32_t>(weapon), dmg);  // gameEventTriggered
    Entity by{};
    auto f = g_remotes.find(from);
    if (f != g_remotes.end() && f->second.spawned && ENTITY::DOES_ENTITY_EXIST(f->second.ped)) by = f->second.ped;
    bool shieldedNow = g.shielded.count(npc) != 0;
    if (shieldedNow) ENTITY::SET_ENTITY_INVINCIBLE(m->ref, FALSE);  // the real hit goes in
    int before = ENTITY::GET_ENTITY_HEALTH(m->ref);
    Hash w = static_cast<Hash>(weapon & 0xFFFFFFFFull);
    bool ok = guardedHurt(m->ref, dmg, by, w ? w : csync::kNoWeapon);
    int after = ENTITY::GET_ENTITY_HEALTH(m->ref);
    bool set = false;
    if ((!ok || after >= before) && csync::healthSettable(m->ref)) {  // the game did not take it: set
        ENTITY::SET_ENTITY_HEALTH(m->ref, std::max(0, before - static_cast<int>(dmg)), by, TRUE, TRUE);
        set = true;
        ++g.hurtsSet;
    }
    if (shieldedNow && ENTITY::GET_ENTITY_HEALTH(m->ref) > 0) ENTITY::SET_ENTITY_INVINCIBLE(m->ref, TRUE);
    if (by.valid() && ENTITY::GET_ENTITY_HEALTH(m->ref) > 0) {
        Vector3 byAt = ENTITY::GET_ENTITY_COORDS(by, FALSE);
        int ran = g.fled >= 0 ? fleeFrom(m->ref, by) : 0;
        if (ran < 0) {
            g.fled = -1;
            logf("npcs: TASK_FLEE_PED faulted (guarded): people hurt in another game no longer run away");
        } else if (ran && csync::often(++g.fled)) {
            logf("npcs: person %u runs from player %u, who hurt them in another game (%d so far)", npc, from, g.fled);
        }
        if (ran <= 0) react(m->ref, &byAt);  // the flinch holds up the start of a run
    } else if (ENTITY::GET_ENTITY_HEALTH(m->ref) > 0) {
        react(m->ref, nullptr);
    }
    if (csync::often(g.hurts))
        logf("npcs: person %u hurt by player %u (%s): %u damage, weapon 0x%llX, health %d -> %d%s (%u so far)", npc, from,
             f != g_remotes.end() ? f->second.name.c_str() : "?", dmg, (unsigned long long)weapon, before,
             ENTITY::GET_ENTITY_HEALTH(m->ref), set ? " (set: the game did not take it)" : "", g.hurts);
}

// trySpawn asks: may this person's copy be made now? A known model, at most kShowMax (making: being made now).
bool mayMake(const Remote& rm, int making) {
    if (!rm.haveInfo || !rm.model || badModel(rm.model)) return false;
    int shown = making;
    for (auto& [id, o] : g_remotes)
        if (o.kind == ENTITY_PED && o.spawned) ++shown;
    return shown < kShowMax;
}

// drive() for a person's copy that died in its owner's game: it dies here too and lies there. true: nothing else.
bool holdDead(Remote& rm) {
    if (!rm.haveHealth || !rm.dead) return false;
    if (!ENTITY::IS_ENTITY_DEAD(rm.ped)) {
        ENTITY::SET_ENTITY_INVINCIBLE(rm.ped, FALSE);
        if (csync::healthSettable(rm.ped)) ENTITY::SET_ENTITY_HEALTH(rm.ped, 0, Entity{}, TRUE, TRUE);
        else if (csync::hasFlags(rm.ped)) csync::killBareAnimal(rm.ped);
    }
    return true;
}

}  // namespace npcsync
