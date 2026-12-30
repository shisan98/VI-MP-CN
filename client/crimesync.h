// S17-S21: Wanted level sync (NODE_WANTED), armed/police NPC combat sync, store robberies, registers, safes and alarms.
// Behind wanted_sync=0, npc_combat_sync=0, robbery_sync=0, alarm_sync=0 in vimp.ini (all off by default).
// Included by vimp.cpp inside its anonymous namespace.
// Log: "crime:" every 60 s with wanted/alarm/robbery counters.
#pragma once
#include "wanted.h"

namespace crimesync {

constexpr uint8_t KIND_HELLO_CRIME = 47, KIND_CRIME_EVENT = 48;
constexpr uint8_t CRIME_ROBBERY_START = 1, CRIME_ROBBERY_PROGRESS = 2, CRIME_ROBBERY_END = 3;
constexpr uint8_t CRIME_REGISTER_LOOTED = 4, CRIME_SAFE_CRACKED = 5, CRIME_ALARM = 6;
constexpr uint64_t kGetWantedScore = 0xB7E09B7422A029FEull;         // GET_WANTED_SCORE
constexpr uint64_t kIsVehAlarmActive = 0xBADBA0A62170658Bull;       // IS_VEHICLE_ALARM_ACTIVATED
constexpr uint64_t kStartVehAlarm = 0x8CE5AE8F25EDCFF7ull;          // START_VEHICLE_ALARM (alarm.h)

struct State {
    bool active = false, broken = false;
    wanted::Sender sent;                            // our own stars
    std::map<uint16_t, wanted::Info> remoteWanted;  // the other players'; wanted::shown on their name tags
    std::map<uint32_t, uint8_t> crimeStates;  // loc_hash -> state
    std::unordered_set<uint16_t> alarmSent;
    alarm::Alarms alarms;  // the others' cars whose alarm started or ended (alarm.h)
    uint64_t stepAt = 0, sumAt = 0;
    uint32_t wantedTx = 0, wantedRx = 0, eventsTx = 0, eventsRx = 0, alarmsApplied = 0, starsSaid = 0;
} g;

inline void reset() {
    g.active = false;
    g.sent = {};
    g.remoteWanted.clear();
    g.crimeStates.clear();
    g.alarmSent.clear();
    g.alarms = {};
}

// Wanted level, robberies and alarms are always on once the server answered HELLO_CRIME (an older server never
// does, and then nothing is sent).
inline bool wantedOn() { return g.active; }
inline bool robberyOn() { return g.active; }
inline bool alarmOn() { return g.active; }

inline void hello() {
    reset();
    sendBlob(KIND_HELLO_CRIME, {});
}

// The stars: GET_PLAYER_WANTED_LEVEL (ped; game+0x3E885A0), what the game shows its player.
inline bool guardedGetWanted(Ped me, int& score, int& stars) {
    __try {
        stars = PLAYER::GET_PLAYER_WANTED_LEVEL(me);
        score = gta::invoke<int>(kGetWantedScore, me);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool guardedIsAlarm(Vehicle v, bool& on) {
    __try {
        on = gta::invoke<BOOL>(kIsVehAlarmActive, v) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// No native ends an alarm that sounds: SET_VEHICLE_ALARM(false) only says the car has none, and it sounds on for its 60 s.
// START_VEHICLE_ALARM asks the game for a time (vehicle, ms, no end, u8 0), but not for a car whose alarm sounds; the
// same with no time ends it.
const GameFn kAskAlarm = {0x570DE40, {0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x30, 0x48, 0x85, 0xC9, 0x74, 0x6C, 0x89}, "alarm time"};

inline bool endAlarm(Vehicle v) {
    if (!carFnsReady() || !headMatches(g_carBase, kAskAlarm) || !scriptLock()) return false;
    bool done = false;
    __try {
        if (const uintptr_t car = carFn<uintptr_t (*)(const void*)>(2)(&v)) {
            reinterpret_cast<void (*)(uintptr_t, uint32_t, uint8_t, uint32_t)>(g_carBase + kAskAlarm.rva)(car, 0, 0, 0);
            done = true;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    scriptUnlock();
    return done;
}

inline bool guardedSetAlarm(Vehicle v, bool on) {
    if (!on) return endAlarm(v);
    __try {
        gta::invoke<void>(kStartVehAlarm, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

inline bool onBlob(uint8_t kind, const std::vector<uint8_t>& b) {
    if (kind == KIND_HELLO_CRIME) {
        g.active = true;
        logf("crime: server syncs wanted/crime/alarms");
        return true;
    }
    if (kind != KIND_CRIME_EVENT || b.size() < 20) return false;
    uint8_t ckind = b[0];
    uint32_t loc = 0;
    std::memcpy(&loc, b.data() + 1, 4);
    uint8_t st = b[17];
    g.crimeStates[loc] = st;
    ++g.eventsRx;
    if (ckind == CRIME_ALARM && alarmOn()) g.alarms.hear(loc, st != 0, nowMs());  // sounded in alarmCopies
    return true;
}

// The copies of the cars whose alarm started or ended, once they are here.
inline void alarmCopies(uint64_t now) {
    g.alarms.forget(now);
    if (g.alarms.told.empty()) return;
    for (auto& [net, rm] : g_remotes) {
        if (rm.kind != ENTITY_VEHICLE || !rm.spawned || !g.alarms.told.count(net) || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        bool sounding = false;
        if (!guardedIsAlarm(rm.ped, sounding)) continue;
        const alarm::Do d = g.alarms.step(net, sounding, now);
        if (d == alarm::Do::Nothing) continue;
        const bool on = d == alarm::Do::Start;
        const bool done = guardedSetAlarm(rm.ped, on);
        if (done) ++g.alarmsApplied;
        if (g.alarmsApplied <= 20) logf("crime: vehicle %u: its alarm %s%s", net, on ? "sounds" : "ends", done ? "" : ": failed (guarded)");
    }
}

// The stars of another player to show, 0 for none.
inline int starsOf(uint16_t net) {
    auto it = g.remoteWanted.find(net);
    return it == g.remoteWanted.end() ? 0 : wanted::shown(it->second);
}
inline void forget(uint16_t net) { g.remoteWanted.erase(net); }

inline void onWantedNode(uint16_t net, const std::vector<uint8_t>& d) {
    wanted::Info w;
    if (!wanted::read(d, w)) return;
    const int was = starsOf(net), is = wanted::shown(w);
    g.remoteWanted[net] = w;
    if (was != is && ++g.starsSaid <= 40) logf("crime: player %u has %d wanted stars (had %d)", net, is, was);
    ++g.wantedRx;
}

inline void reportCrime(uint8_t ckind, uint32_t locHash, float x, float y, float z, uint8_t state) {
    if (!g.active || g_myId < 0) return;
    std::vector<uint8_t> b(20, 0);
    b[0] = ckind;
    std::memcpy(b.data() + 1, &locHash, 4);
    float pos[3] = {x, y, z};
    std::memcpy(b.data() + 5, pos, 12);
    b[17] = state;
    uint16_t meId = static_cast<uint16_t>(g_myId);
    std::memcpy(b.data() + 18, &meId, 2);
    sendBlob(KIND_CRIME_EVENT, b);
    ++g.eventsTx;
}

inline void step(Ped me, uint64_t now) {
    if (g.broken || g_myId < 0 || !me.valid()) return;
    bool wOn = wantedOn(), aOn = alarmOn(), rOn = robberyOn();
    if (!wOn && !aOn && !rOn) return;
    if (now - g.sumAt >= 60000) {
        if (g.sumAt && (g.wantedTx || g.wantedRx || g.eventsTx || g.eventsRx || g.alarmsApplied))
            logf("crime: wanted tx %u rx %u, events tx %u rx %u, alarms %u", g.wantedTx, g.wantedRx, g.eventsTx, g.eventsRx, g.alarmsApplied);
        g.sumAt = now;
    }
    if (now - g.stepAt < 500) return;
    g.stepAt = now;
    if (wOn) {
        int score = 0, stars = 0;
        if (!guardedGetWanted(me, score, stars)) {
            g.broken = true;
            logf("crime: off: reading our wanted stars failed (guarded)");
            return;
        }
        wanted::Info w;
        w.stars = static_cast<uint8_t>(std::clamp(stars, 0, 255));
        w.score = score > 0 ? static_cast<uint32_t>(score) : 0;
        w.flags = wanted::kRead;
        if (g.sent.due(w.stars, w.score, now)) {
            const Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
            w.pos[0] = at.x;
            w.pos[1] = at.y;
            w.pos[2] = at.z;
            pushNode(static_cast<uint16_t>(g_myId), wanted::NODE_WANTED, wanted::write(w));
            ++g.wantedTx;
        }
    }
    if (aOn && g.active) {
        alarmCopies(now);
        for (auto& [loc, mv] : g_myVehicles) {
            if (!mv.net || !ENTITY::DOES_ENTITY_EXIST(mv.veh)) continue;
            bool on = false;
            if (!guardedIsAlarm(mv.veh, on)) continue;
            bool was = g.alarmSent.count(mv.net) != 0;
            if (on != was) {
                if (on) g.alarmSent.insert(mv.net); else g.alarmSent.erase(mv.net);
                Vector3 at = ENTITY::GET_ENTITY_COORDS(mv.veh, FALSE);
                reportCrime(CRIME_ALARM, alarm::locOf(mv.net), at.x, at.y, at.z, on ? 1 : 0);
            }
        }
    }
}

}  // namespace crimesync
