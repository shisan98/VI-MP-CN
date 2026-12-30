// Going in and out of an interior (F16): indoors.h has the rules and the node, indoors_test.exe checks them. Ours: the
// room our ped is in, read 5 times a second on foot. Theirs: a copy on foot that stays out of the interior its player is
// in, or in one its player left, is put right.
// The natives, as this build's exe has them (each handler read in it): GET_ROOM_KEY_FROM_ENTITY (ped) -> u32, 0 outside;
// GET_INTERIOR_AT_COORDS (vector) -> handle; IS_VALID_INTERIOR, IS_INTERIOR_READY (handle); FORCE_ROOM_FOR_ENTITY
// (entity, handle): it takes no room key here, the lists' third argument is not read, and the game finds the room by the
// entity's place; CLEAR_ROOM_FOR_ENTITY (entity).
// The log ("indoors:"): our turns, and each copy put in or out (40 lines at most).
#pragma once
#include "indoors.h"

namespace indoorsync {

constexpr uint64_t kRoomOf = 0x14AD5039F891B91Full, kInteriorAt = 0xA3B96F8F322C9361ull, kValid = 0xA6086093FE83E4CEull,
                   kReady = 0x2BA240376BEA9F2Dull, kPutIn = 0xB36896BA43D65676ull, kPutOut = 0x4035EC575E89D2A4ull;

struct Theirs {
    indoors::Copy c;
    Ped ped{};
};
std::unordered_map<uint16_t, Theirs> g_theirs;
indoors::Sender g_sent;
uint64_t g_nextAt = 0;
bool g_broken = false;
int g_lines = 0;

void broke(const char* what) {
    if (!g_broken) logf("indoors: %s faulted (guarded): rooms are not shared", what);
    g_broken = true;
}
bool readRoom(Ped p, uint32_t& room) {
    __try {
        room = gta::invoke<Hash>(kRoomOf, p);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The interior at `at` that is loaded; 0: none.
bool readInterior(Vector3 at, int& interior) {
    __try {
        interior = gta::invoke<int>(kInteriorAt, at);
        if (interior && (!gta::invoke<BOOL>(kValid, interior) || !gta::invoke<BOOL>(kReady, interior))) interior = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool putCopy(Ped p, int interior) {
    __try {
        if (interior) gta::invoke<void>(kPutIn, p, interior, 0u);
        else gta::invoke<void>(kPutOut, p);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void theirs(uint64_t now) {
    for (auto it = g_theirs.begin(); it != g_theirs.end();) {
        auto r = g_remotes.find(it->first);
        if (r == g_remotes.end()) {
            it = g_theirs.erase(it);
            continue;
        }
        Remote& rm = r->second;
        Theirs& t = it->second;
        ++it;
        if (rm.kind != ENTITY_PLAYER || !rm.spawned || rm.stale || rm.dead || rm.vehNet || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        if (!(t.ped == rm.ped)) {  // a new copy: its tries start over
            t.ped = rm.ped;
            const uint32_t want = t.c.want;
            t.c = indoors::Copy{};
            t.c.want = want;
        }
        uint32_t have = 0;
        if (!readRoom(rm.ped, have)) return broke("reading a copy's room");
        if (have == t.c.want) {
            t.c.step(have, have != 0, now);
            continue;
        }
        int interior = 0;
        if (!readInterior(ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE), interior)) return broke("reading the interior at a copy");
        const indoors::Do what = t.c.step(have, interior != 0, now);
        if (what == indoors::Do::None) continue;
        if (!putCopy(rm.ped, what == indoors::Do::PutIn ? interior : 0)) return broke("putting a copy in or out");
        if (++g_lines <= 40)
            logf("indoors: player %u (%s) is in room 0x%08X, its copy in 0x%08X: put %s (try %d)", r->first, rm.name.c_str(), t.c.want, have,
                 what == indoors::Do::PutIn ? "in" : "out", t.c.tries);
    }
}

// Each frame; it looks 5 times a second.
void step(Ped me, uint64_t now) {
    if (g_broken || g_myId < 0 || now < g_nextAt) return;
    g_nextAt = now + 200;
    if (ENTITY::DOES_ENTITY_EXIST(me) && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) {
        uint32_t room = 0;
        if (!readRoom(me, room)) return broke("reading our room");
        if (g_sent.step(room, now)) {
            pushNode(static_cast<uint16_t>(g_myId), indoors::NODE_INDOORS, indoors::write(room));
            if (++g_lines <= 40) logf(room ? "indoors: we are in room 0x%08X; sent" : "indoors: we are outside (0x%08X); sent", room);
        }
    }
    theirs(now);
}

// An INDOORS node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != indoors::NODE_INDOORS) return false;
    uint32_t room = 0;
    if (indoors::read(d, room)) g_theirs[from].c.told(room);
    return true;
}

// After WELCOME: ours goes again to the new server.
void hello() {
    g_sent = indoors::Sender{};
    g_theirs.clear();
}

}  // namespace indoorsync
