// A vehicle's look and state the same in every game: its preset (variant, paint and fitted parts), its doors, tyres,
// windows and health, whether it burns out and its headlights go from whoever drives it to the others in
// NODE_VEHSTATE (vehstate.h), and their copies apply what differs.
// Included by vimp.cpp inside its
// namespace, after pendingguard.h; log lines start "veh state:", "veh look:", "veh paint:" and
// "veh lights:".
//
// Ported from ReVIved-MP (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182), client/src/game/dedicated.rs
// (veh_look_comp, veh_preset, veh_preset_tick, VehNatives and veh_status_tick), GPL-3.0-or-later, Copyright (c) the
// ReVIvedMP contributors.
// Changed: written in C++ for VI:MP's client; preset and state go in one state node of the vehicle entity; a car
// handed over keeps the preset its maker said; a repair is told by a broken part becoming whole (not only by the
// whole car reading as new); doors are left alone on a copy while someone gets in or out; burnout and lights are
// added (the lights' reader is not from there: it was read from the game's dump).
#pragma once

namespace vsync {

// ---- the preset --------------------------------------------------------------------------------
// The game's lookup of a vehicle's appearance component by its id (component 0x1E), as the worker of
// _APPLY_VEHICLE_PRESET_BY_HASH uses it; the preset is the u32 at the component's +0x2E4.
const GameFn kLookComp = {
    0x4E68150, {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3A, 0x81, 0xE1},
    "appearance lookup"};
constexpr uint32_t kPresetAt = 0x2E4;
constexpr uint64_t kApplyPreset = 0x6641A3E95C5A9BCFull;  // _APPLY_VEHICLE_PRESET_BY_HASH(vehicle, preset)

// ---- the lights' reader --------------------------------------------------------------------------
// No native reads a vehicle's lights. SET_VEHICLE_LIGHTS and SET_VEHICLE_FULLBEAM write them as variables of the
// vehicle, looked up by its id, and the game's own code reads them back with the function below (read from the dump).
const GameFn kStateStore = {
    0x4E9DBE0, {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x75, 0x3A, 0x81, 0xE1},
    "vehicle variables lookup"};
const GameFn kStateBool = {
    0x6BD00, {0x56, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xCE, 0x89, 0xD1, 0xE8, 0xD1, 0x01, 0x00, 0x00, 0x83},
    "vehicle variable read"};
constexpr uint32_t kLightsVar = 0xC6A2C4F2, kHighBeamVar = 0xE3A0BAC9;
// The indicators are variables of the same store: the setter of the left and the right one (game+0x4A9D340) and the
// native that reads them (_0x72108D977846C5D0, game+0x4AA7640) name the first two, and the hazard lights' setter
// (_0x88638E3B8C6873BA, game+0x591B9D0) the third. Only one of the three is on at a time: turning one on turns the
// others off (game+0x6C4F0), so left and right together are not the hazard lights.
constexpr uint32_t kLeftVar = 0xE91D4563, kRightVar = 0xF9C8D7FC, kHazardVar = 0x45497C0D;

// The lights for flying are two more variables of that store. The game sets them at each update of a plane or a helicopter
// (game+0x4EC17D0): for one flown by a player by its height over the ground, its speed and its landing gear; for any other
// it leaves them as they are, which on a copy is off. No native writes them. SET_VEHICLE_LIGHTS writes its own variable with
// kSetHeld, which also keeps the update from changing it; kSetFree sets one and gives it back to the update.
constexpr uint32_t kFlightVars[] = {0x7D431096, 0x46772250};  // vehstate::kFlightLow, kFlightNear
const GameFn kSetHeld = {
    0x19B8ECF, {0x41, 0xB2, 0x01, 0x44, 0x88, 0x54, 0x24, 0x28, 0x44, 0x88, 0x54, 0x24, 0x20, 0xE8, 0x0F, 0x36},
    "vehicle variable write (held)"};
const GameFn kSetFree = {
    0x6D9A6, {0xC6, 0x44, 0x24, 0x20, 0x01, 0x49, 0x89, 0x42, 0x60, 0x31, 0xC0, 0x88, 0x44, 0x24, 0x48, 0x88},
    "vehicle variable write (free)"};
constexpr uint32_t kSetHeldRva = 0x19B8E40, kSetFreeRva = 0x6D920;  // where those two begin: both begin alike
// All that tells of an aircraft's lights, for the log: the two above, headlights, high beams, searchlight and the ones the
// game sets along with the headlights.
constexpr uint32_t kLightVars[] = {0x7D431096, 0x46772250, kLightsVar, kHighBeamVar, 0xC933E605, 0x964DEABD, 0x82C20DEF, 0x3EDD8F5C, 0x9A7EC23C, 0x4033CB99, 0x3A6B40DB, 0xBD3F844B};

constexpr uint64_t kGetPaintSlot = 0x5F92584040AFFA8Bull;  // (vehicle, slot) -> item
constexpr uint64_t kFitModItem = 0xF8D9720AB9633C40ull;    // (vehicle, item, false)
constexpr uint64_t kRemoveModItem = 0xBAF45734DD937C4Eull;  // (vehicle, item)
constexpr uint32_t kPaint1 = 0xFDB508CBu, kPaint2 = 0x96853611u;
constexpr uint32_t kSirenParts[] = {0x4FD248B1u, 0xE98F6CA0u, 0xECEABCD5u, 0x8B99F1D5u};

int g_flight = 0;  // the lights for flying can be written
int g_on = -1, g_look = -1, g_lights = -1, g_paint = -1;  // -1 not checked, 0 off, 1 on
uintptr_t g_base = 0;

// What the server holds of each vehicle, as far as we know: said by its driver, or sent by us.
struct Known {
    vehstate::State st;
    uint16_t version = 0;  // of the node: the next one we send is newer
    bool any = false;
    uint64_t sentAt = 0, saidAt = 0;
    Vehicle read;          // ours: the handle whose first reading was logged
    uint64_t hitAt = 0;    // ours: when others' hits (KIND_VEH_HIT) were last broken on it: read and sent at any range
};
std::map<uint16_t, Known> g_known;
// C12: windows and tyres others broke on their copies of our vehicles (KIND_VEH_HIT), broken on ours at the next step.
struct HitIn { uint16_t net; uint8_t windows, tyres, engine, tank; uint8_t again = 0; };
std::vector<HitIn> g_hitsIn;
// D2: doors others opened or shut on their copies of our vehicles (KIND_VEH_DOORS), moved on ours at the next step.
struct DoorsIn { uint16_t net; uint8_t moved, open; };
std::vector<DoorsIn> g_doorsIn;
// Models on which SMASH_VEHICLE_WINDOW left a copy's window in place (seen on a synctest copy, 21-12): their copies
// have windows removed at once, as before, for the rest of the session.
std::set<uint64_t> g_noSmash;
// A copy of someone else's vehicle, and what we did to it.
struct Copy {
    Vehicle v;
    uint64_t since = 0;
    uint32_t preset = 0;  // the preset the tries are for
    int tries = 0;
    uint64_t triedAt = 0;
    bool said = false;  // applied or refused, once
    // The paint: the items the tries are for, as the preset's.
    uint32_t paintPri = 0, paintSec = 0;
    int paintTries = 0;
    uint64_t paintAt = 0;
    bool paintSaid = false;
    // What we last put on it (read from it first).
    vehstate::State have;
    bool haveRead = false;
    uint8_t doorsFell = 0;      // its doors that fell onto the ground here once
    bool partsSettled = false;  // its parts compared once since it was made: what breaks after that breaks live
    uint64_t partsAfter = 0;  // not before: it was just made or dressed
    uint64_t lightsAt = 0, lightsSaidAt = 0;
    uint8_t lightsWant = 0;
    int lightsTries = 0;
    bool highHeld = false;  // its high beams took and are kept on (keepHighBeams)
    int highAgain = 0;      // how many times they were put back on since
    // Someone getting in or out: its doors are left alone until then.
    uint64_t busyUntil = 0, saidAt = 0;
    Entity seats[4] = {};
    bool seatsRead = false, weIn = false;
    bool wrecked = false;  // blown up here because its driver's blew up
    uint64_t blewAt = 0;   // when, and where its explosion was last said not to be ours
    Vector3 blewPos{};
    vehstate::EngineWatch engine;  // D8
    bool horn = false, engineOn = false, sirenAudio = false, locked = false;  // horn: the copy's is sounding (ours)
    uint64_t sirenAt = 0;     // when the copy's siren was last set (at most every 1.5 s)
    uint64_t roofAt = 0;      // when the copy's roof was last moved (at most every 2 s)
    uint64_t fireAt = 0;      // when we last set the copy on fire (at most every 3 s)
    vehstate::GearWatch gear;  // K5
    vehstate::SearchlightWatch searchlight;  // K4
    vehstate::FlightLights flight;           // D4: a plane's or a helicopter's lights for flying
    bool fireLit = false;     // the copy burns because we lit it (only that fire is put out here)
    bool sirenParts = false;  // the police parts fitted (once: they were fitted every frame before)
    uint8_t indicators = 0;     // what its driver's were when last set here
    uint64_t indicatorsAt = 0;  // when the copy's indicators were last set
    vehstate::RadioWatch radio;  // D9
    uint16_t loose = 0;  // D11: the parts taken off it here as its owner's
    uint8_t rolled = 0;  // D12: its windows that are only rolled down
    // C12: windows and tyres broken here that we told its owner of (KIND_VEH_HIT), and when we last looked.
    uint8_t toldWindows = 0, toldTyres = 0;
    uint64_t hitScanAt = 0;
    vehstate::HurtWatch engineHurt, tankHurt;
    uint64_t hurtLookAt = 0;
    vehstate::DoorWatch doors;  // D2: doors opened or shut here by us
    uint64_t doorsPutAt = 0;    // when its doors were last moved as its owner's: still swinging for a while
    // Windows smashed on it (SMASH_VEHICLE_WINDOW): looked at again at smashCheckAt, and removed if still there.
    uint8_t smashCheck = 0;
    uint64_t smashCheckAt = 0;
    // Tyres burst on it: looked at again at tyreCheckAt, and burst again if still whole.
    uint64_t tyreCheckAt = 0;
    int tyreTries = 0;
};
std::map<uint16_t, Copy> g_copies;
std::map<uint16_t, uint16_t> g_playerCar;  // remote player -> the vehicle its VEHICLE node last named (0: none)
std::map<uint16_t, uint16_t> g_playerLeft;  // and the one it last got out of
uint64_t g_lastStep = 0;

bool on() {
    if (g_on >= 0) return g_on == 1;
    g_on = 0;
    g_on = 1;
    logf("veh state: on (node %u)", vehstate::NODE_VEHSTATE);
    g_look = 0;
    g_base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (!g_base) logf("veh look: off: no game image");
    else if (!headMatches(g_base, kLookComp) || !headMatches(g_base, kObjectFromRef)) {
        const GameFn& f = !headMatches(g_base, kLookComp) ? kLookComp : kObjectFromRef;
        logf("veh look: off: the %s at +0x%X is not what the dump has (%s)", f.what, f.rva, headText(g_base, f.rva).c_str());
    } else {
        g_look = 1;
        logf("veh look: on (appearance lookup matches the dump)");
    }
    g_paint = 0;
    if (!vimp::gamehost::has_native({kGetPaintSlot}) || !vimp::gamehost::has_native({kFitModItem}) || !vimp::gamehost::has_native({kRemoveModItem}))
        logf("veh paint: off: mod-slot natives not in this game");
    else if (!g_base || !headMatches(g_base, kLookComp) || !headMatches(g_base, kObjectFromRef))
        logf("veh paint: off: the mod component's lookup is not what the dump has");
    else {
        g_paint = 1;
        logf("veh paint: on (mod-slot natives found; Kerosene vehcustom path)");
    }
    g_lights = 0;
    if (!g_base) logf("veh lights: off: no game image");
    else {
        const GameFn* wrong = nullptr;
        for (const GameFn* f : {&kStateStore, &kStateBool, &kObjectFromRef})
            if (!wrong && !headMatches(g_base, *f)) wrong = f;
        if (wrong) {
            logf("veh lights: off: the %s at +0x%X is not what the dump has (%s)", wrong->what, wrong->rva,
                 headText(g_base, wrong->rva).c_str());
        } else {
            g_lights = 1;
            g_flight = headMatches(g_base, kSetHeld) && headMatches(g_base, kSetFree) && carFnsReady();
            logf("veh lights: on (the lights' reader matches the dump%s)", g_flight ? "" : "; not an aircraft's lights for flying");
        }
    }
    return true;
}

uint64_t lookComp(uint32_t id) {
    __try {
        return reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kLookComp.rva)(id);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// false: not readable (no object, no component).
bool readPreset(Vehicle v, uint32_t& preset) {
    uintptr_t object = 0;
    uint32_t id = 0;
    if (g_look != 1 || !vehicleObject(v, object, id)) return false;
    uint64_t comp = lookComp(id);
    return comp >= 0x10000 && readU32(static_cast<uintptr_t>(comp) + kPresetAt, preset);
}

// 1 read, 0 the vehicle has no variables, -1 the call faulted.
int askLights(uint32_t id, bool& lights, bool& high) {
    __try {
        uint64_t store = reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kStateStore.rva)(id);
        if (store < 0x10000) return 0;
        auto get = reinterpret_cast<bool (*)(uint64_t, uint32_t)>(g_base + kStateBool.rva);
        lights = get(store, kLightsVar);
        high = get(store, kHighBeamVar);
        return 1;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool readLights(Vehicle v, bool& lights, bool& high) {
    uintptr_t object = 0;
    uint32_t id = 0;
    if (g_lights != 1 || !vehicleObject(v, object, id)) return false;
    int got = askLights(id, lights, high);
    if (got < 0) {
        g_lights = 0;
        logf("veh lights: off: reading them failed (guarded)");
    }
    return got == 1;
}

// Which of `n` variables are on, a bit for each. false: not readable.
bool readVars(Vehicle v, const uint32_t* vars, int n, uint32_t& on) {
    on = 0;
    uintptr_t object = 0;
    uint32_t id = 0;
    if (g_lights != 1 || !vehicleObject(v, object, id)) return false;
    __try {
        uint64_t store = reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kStateStore.rva)(id);
        if (store < 0x10000) return false;
        auto get = reinterpret_cast<bool (*)(uint64_t, uint32_t)>(g_base + kStateBool.rva);
        for (int i = 0; i < n; ++i)
            if (get(store, vars[i])) on |= 1u << i;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint8_t readFlight(Vehicle v) {
    uint32_t on = 0;
    return readVars(v, kFlightVars, 2, on) ? static_cast<uint8_t>(on) : uint8_t(0);
}

// One light for flying, written as SET_VEHICLE_LIGHTS writes its own (game+0x58E0240), with the natives' lock.
bool putVar(uint32_t id, uint32_t var, bool on, bool held) {
    __try {
        uint64_t store = reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kStateStore.rva)(id);
        if (store < 0x10000) return true;
        alignas(16) uint8_t done[0x70] = {};  // what to call once it is set: nothing
        reinterpret_cast<void (*)(uint64_t, const uint32_t*, uint8_t, bool, uint32_t, uint32_t, void*)>(
            g_base + (held ? kSetHeldRva : kSetFreeRva))(store, &var, 4, on, 0, 0, done);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void putFlight(Vehicle v, uint8_t bits, bool on, bool held) {
    uintptr_t object = 0;
    uint32_t id = 0;
    if (!g_flight || !bits || !vehicleObject(v, object, id) || !scriptLock()) return;
    bool ok = true;
    for (int i = 0; i < 2 && ok; ++i)
        if (bits & (1 << i)) ok = putVar(id, kFlightVars[i], on, held);
    scriptUnlock();
    if (!ok) {
        g_flight = 0;
        logf("veh lights: an aircraft's lights for flying: off, writing them failed (guarded)");
    }
}

// Every light of an aircraft of ours when one changes: which ones a pilot's button moves is seen here.
void sayAircraftLights(uint16_t net, Vehicle v, const char* whose) {
    static std::map<uint16_t, uint32_t> last;
    static int lines = 0;
    uint32_t on = 0;
    if (lines >= 60 || !readVars(v, kLightVars, sizeof kLightVars / sizeof kLightVars[0], on)) return;
    auto it = last.find(net);
    if (it != last.end() && it->second == on) return;
    last[net] = on;
    ++lines;
    logf("veh lights: %s aircraft (vehicle %u): low %d near %d headlights %d high %d searchlight %d, all 0x%03X%s", whose, net, on & 1, on >> 1 & 1,
         on >> 2 & 1, on >> 3 & 1, on >> 4 & 1, on, lines == 60 ? " (last of these lines)" : "");
}

// The indicators as VEHSTATE flags; both: the hazard lights. false: not readable.
bool readIndicators(Vehicle v, uint8_t& flags) {
    flags = 0;
    uintptr_t object = 0;
    uint32_t id = 0;
    if (g_lights != 1 || !vehicleObject(v, object, id)) return false;
    __try {
        uint64_t store = reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kStateStore.rva)(id);
        if (store < 0x10000) return false;
        auto get = reinterpret_cast<bool (*)(uint64_t, uint32_t)>(g_base + kStateBool.rva);
        if (get(store, kHazardVar)) flags = vehstate::kIndicatorLeft | vehstate::kIndicatorRight;
        else if (get(store, kLeftVar)) flags = vehstate::kIndicatorLeft;
        else if (get(store, kRightVar)) flags = vehstate::kIndicatorRight;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool putLights(Vehicle v, bool lights, bool high, bool setLights, bool setHigh) {
    __try {
        if (setLights) gta::invoke<void>(0x6AD351829D60F5F1ull, v, lights ? 2 : 1);  // SET_VEHICLE_LIGHTS: on, off
        if (setHigh) gta::invoke<void>(0x9408EC238C9C66B2ull, v, high ? TRUE : FALSE);  // SET_VEHICLE_FULLBEAM
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool applyPreset(Vehicle v, uint32_t preset) {
    __try {
        gta::invoke<void>(kApplyPreset, v, preset);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

uint32_t paintSlot(Vehicle v, uint32_t slot) {
    __try {
        return vehstate::paintItem(gta::invoke<uint32_t>(kGetPaintSlot, v, static_cast<uint64_t>(slot)), slot);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// false: neither slot has an item (or the vehicle has no mod component).
bool readPaint(Vehicle v, uint32_t& pri, uint32_t& sec) {
    pri = sec = 0;
    if (g_paint != 1) return false;
    pri = paintSlot(v, kPaint1);
    sec = paintSlot(v, kPaint2);
    return pri || sec;
}

bool fitMod(Vehicle v, uint32_t item) {
    __try {
        gta::invoke<void>(kFitModItem, v, static_cast<uint64_t>(item), uint64_t(0));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Whether the vehicle has the mod component its items are in. The fit and remove natives do not check: without it they
// read through a null pointer while they hold the game's script lock (their handlers, game+0x4A7E390 and
// game+0x4A8CF40), and a guarded fault there would leave the lock taken. So nothing is fitted before this says yes.
bool hasModComp(Vehicle v) {
    uintptr_t object = 0;
    uint32_t id = 0;
    return vehicleObject(v, object, id) && lookComp(id) >= 0x10000;
}

// As the mod shop does: the item in the slot off, the new one on. false: a call faulted.
bool putPaint(Vehicle v, uint32_t slot, uint32_t item) {
    __try {
        const uint32_t cur = paintSlot(v, slot);
        if (!item || cur == item) return true;
        if (cur) gta::invoke<void>(kRemoveModItem, v, static_cast<uint64_t>(cur));
        return fitMod(v, item);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

void applySiren(Vehicle v) {
    for (uint32_t part : kSirenParts) fitMod(v, part);
}

// ---- the parts ---------------------------------------------------------------------------------
// The title's own queries and setters (bit = door, wheel or window index). Guarded: one that fails turns them off.
bool g_partsBroken = false;

bool tyreBurst(Vehicle v, int i) { return gta::invoke<BOOL>(0x0522993D57192214ull, v, i, FALSE) != FALSE; }  // IS_VEHICLE_TYRE_BURST

// doorsWere: the doors open at the last look (vehstate::doorOpen).
bool askParts(Vehicle v, uint8_t (&b)[vehstate::kParts], uint8_t doorsWere) {
    __try {
        for (int k = 0; k < vehstate::kBody; ++k) b[k] = 0;
        for (int i = 0; i < 6; ++i) {
            uint8_t bit = static_cast<uint8_t>(1 << i);
            // GET_VEHICLE_DOOR_ANGLE_RATIO: the same angle IS_VEHICLE_DOOR_FULLY_OPEN compares with 0.99 (game+0x4AAC040,
            // game+0x4AA78D0), 0 for a door the model lacks.
            if (vehstate::doorOpen(gta::invoke<float>(0x098A5D55219FEBD4ull, v, i), (doorsWere & bit) != 0)) b[vehstate::kDoorsOpen] |= bit;
            if (gta::invoke<BOOL>(0xFD52CBFD168644A9ull, v, i)) b[vehstate::kDoorsBroken] |= bit;  // IS_VEHICLE_DOOR_BROKEN
            if (tyreBurst(v, i)) b[vehstate::kTyres] |= bit;
            if (!gta::invoke<BOOL>(0xC1FA4ED3F186EF59ull, v, i)) b[vehstate::kWindows] |= bit;      // IS_VEHICLE_WINDOW_INTACT
        }
        b[vehstate::kBody] = vehstate::health(gta::invoke<float>(0x81CC3E91BDEEC47Aull, v));    // GET_VEHICLE_BODY_HEALTH
        b[vehstate::kEngine] = vehstate::health(gta::invoke<float>(0xBC4DDF7E6F240053ull, v));  // GET_VEHICLE_ENGINE_HEALTH
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The windows of `gone`, just read, that are only rolled down (vehstate::rolledDown). A query that fails: broken, as before.
uint8_t readRolled(Vehicle v, uint8_t gone, uint8_t wasGone, uint8_t wasRolled) {
    if (!gone) return 0;
    __try {
        return vehstate::rolledDown(gone, wasGone, wasRolled, vimp::gamehost::vehicle_glass_whole({v.a, v.b}));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool rollWindows(Vehicle v, uint8_t mask, bool down) {
    __try {
        for (int i = 0; i < 6; ++i)
            if (mask & (1 << i)) vimp::gamehost::roll_vehicle_window({v.a, v.b}, i, down);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool readParts(Vehicle v, uint8_t (&b)[vehstate::kParts], uint8_t doorsWere = 0) {
    if (g_partsBroken) return false;
    if (askParts(v, b, doorsWere)) return true;
    g_partsBroken = true;
    logf("veh state: parts off: a vehicle query failed (guarded)");
    return false;
}

// Another player's car is kept invincible here, and the game bursts no tyre and smashes no window of an invincible car (2026-12-26):
// it is not one for the length of the call.
void burstTyre(Vehicle v, int i) {
    ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
    gta::invoke<void>(0x7EBEF0D1E7E88C8Dull, v, i, FALSE, 1000.f);  // SET_VEHICLE_TYRE_BURST
    ENTITY::SET_ENTITY_INVINCIBLE(v, TRUE);
}
void smashWindow(Vehicle v, int i) {
    ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
    gta::invoke<void>(0x6E20D1C36CF323AEull, v, i);  // SMASH_VEHICLE_WINDOW
    ENTITY::SET_ENTITY_INVINCIBLE(v, TRUE);
}

// What differs between `have` and `want` is put on `v`. Returns the calls made, -1 when one failed. `made`: the copy was
// just made, so a door it lacks was lost before, elsewhere.
// smash: a window broken now breaks (SMASH_VEHICLE_WINDOW, its glass falls) and is added to `smashed`; else it is
// removed (REMOVE_VEHICLE_WINDOW), as on a copy just made. rolled: the windows that are only down at its owner's.
int putParts(Vehicle v, const uint8_t (&have0)[vehstate::kParts], const uint8_t (&want)[vehstate::kParts], bool made,
             bool smash, uint8_t rolled, uint8_t& smashed, uint8_t& fell) {
    __try {
        uint8_t have[vehstate::kParts];
        std::memcpy(have, have0, sizeof have);
        int calls = 0;
        if (vehstate::needsRepair(have, want)) {
            gta::invoke<void>(0x562E51A9867EED7Dull, v);  // SET_VEHICLE_FIXED
            ++calls;
            std::memcpy(have, vehstate::State{}.parts, sizeof have);
        }
        if (std::abs(want[vehstate::kBody] - have[vehstate::kBody]) >= 8) {
            gta::invoke<void>(0x0D73985FAA33551Bull, v, want[vehstate::kBody] / 250.f);  // SET_VEHICLE_BODY_HEALTH
            ++calls;
        }
        if (std::abs(want[vehstate::kEngine] - have[vehstate::kEngine]) >= 8) {
            gta::invoke<void>(0x74B9AB107423A466ull, v, want[vehstate::kEngine] / 250.f);  // SET_VEHICLE_ENGINE_HEALTH
            ++calls;
        }
        for (int i = 0; i < 6; ++i) {
            uint8_t bit = static_cast<uint8_t>(1 << i);
            bool broken = (want[vehstate::kDoorsBroken] & bit) != 0;
            if (broken && !(have[vehstate::kDoorsBroken] & bit)) {
                // Its last argument FALSE: the door falls off onto the ground. TRUE deleted it, and the door was seen
                // vanishing from the copy instead of falling (synctest 19-12, detach lane). A copy just made lacks it
                // from the start (TRUE): a fallen door stays on the ground, and one fell each time such a car's copy was
                // made again, as it came near (synctest 21-12, a heap of doors by the detach lane).
                // One that fell from this copy before and was repaired (`fell`) goes with no door on the ground either:
                // each repair and break left one more there (26-12).
                gta::invoke<void>(0x5E39287F699930DFull, v, i, made || (fell & bit) ? TRUE : FALSE);  // SET_VEHICLE_DOOR_BROKEN
                if (!made) fell |= bit;
                ++calls;
            } else if (!broken && ((want[vehstate::kDoorsOpen] ^ have[vehstate::kDoorsOpen]) & bit)) {
                if (want[vehstate::kDoorsOpen] & bit) gta::invoke<void>(0x5B98DBEDAAF31C6Dull, v, i, FALSE, FALSE);  // SET_VEHICLE_DOOR_OPEN
                else gta::invoke<void>(0xE02F15F695C3DB46ull, v, i, FALSE);  // SET_VEHICLE_DOOR_SHUT
                ++calls;
            }
            if ((want[vehstate::kTyres] & bit) && !(have[vehstate::kTyres] & bit)) {
                burstTyre(v, i);
                ++calls;
            }
            if ((want[vehstate::kWindows] & bit) && !(have[vehstate::kWindows] & bit)) {
                if (rolled & bit) {
                    vimp::gamehost::roll_vehicle_window({v.a, v.b}, i, true);
                } else if (smash) {
                    // SMASH_VEHICLE_WINDOW (natives batch 1: OpenRage "model-verified"; its handler, rva 0x04A95660,
                    // reads the vehicle and the window index as REMOVE_VEHICLE_WINDOW's does and calls the game's
                    // damage on that window's part).
                    smashWindow(v, i);
                    smashed |= bit;
                } else {
                    gta::invoke<void>(0xEA0D220E8BA0EA5Dull, v, i);  // REMOVE_VEHICLE_WINDOW
                }
                ++calls;
            }
        }
        return calls;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The windows of `mask` still intact on `v` (IS_VEHICLE_WINDOW_INTACT). False: a query failed.
bool windowsIntact(Vehicle v, uint8_t mask, uint8_t& intact) {
    __try {
        intact = 0;
        for (int i = 0; i < 6; ++i)
            if ((mask & (1 << i)) && gta::invoke<BOOL>(0xC1FA4ED3F186EF59ull, v, i)) intact |= static_cast<uint8_t>(1 << i);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// The tyres of `mask` still whole on `v` are burst again. How many; -1: a native failed.
int burstAgain(Vehicle v, uint8_t mask) {
    __try {
        int n = 0;
        for (int i = 0; i < 6; ++i)
            if ((mask & (1 << i)) && !tyreBurst(v, i)) {
                burstTyre(v, i);
                ++n;
            }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

bool removeWindows(Vehicle v, uint8_t mask) {
    __try {
        for (int i = 0; i < 6; ++i)
            if (mask & (1 << i)) gta::invoke<void>(0xEA0D220E8BA0EA5Dull, v, i);  // REMOVE_VEHICLE_WINDOW
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// Others' hits on our vehicle `v`: each window still intact is smashed, each tyre not burst is burst. The calls made
// (0: all were broken already), -1 when one failed.
int breakOurs(Vehicle v, uint8_t windows, uint8_t tyres, uint8_t engine, uint8_t tank) {
    __try {
        int calls = 0;
        for (int i = 0; i < 6; ++i) {
            if ((windows & (1 << i)) && gta::invoke<BOOL>(0xC1FA4ED3F186EF59ull, v, i)) {  // IS_VEHICLE_WINDOW_INTACT
                gta::invoke<void>(0x6E20D1C36CF323AEull, v, i);  // SMASH_VEHICLE_WINDOW
                ++calls;
            }
            if ((tyres & (1 << i)) && !tyreBurst(v, i)) {
                gta::invoke<void>(0x7EBEF0D1E7E88C8Dull, v, i, FALSE, 1000.f);  // SET_VEHICLE_TYRE_BURST
                ++calls;
            }
        }
        if (engine || tank) {
            vimp::gamehost::hurt_vehicle({v.a, v.b}, engine / 250.f, tank / 250.f);
            ++calls;
        }
        return calls;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// Others' doors on our vehicle `v` (D2): each of `moved` opened or shut as `open` says, unless it is off. -1: a call failed.
int moveDoors(Vehicle v, uint8_t moved, uint8_t open) {
    __try {
        int calls = 0;
        for (int i = 0; i < 6; ++i) {
            if (!(moved & (1 << i)) || gta::invoke<BOOL>(0xFD52CBFD168644A9ull, v, i)) continue;      // IS_VEHICLE_DOOR_BROKEN
            if (open & (1 << i)) gta::invoke<void>(0x5B98DBEDAAF31C6Dull, v, i, FALSE, FALSE);  // SET_VEHICLE_DOOR_OPEN
            else gta::invoke<void>(0xE02F15F695C3DB46ull, v, i, FALSE);                         // SET_VEHICLE_DOOR_SHUT
            ++calls;
        }
        return calls;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

// The doors of a copy near us that stands still, for DoorWatch. false: too far, moving, or a query failed.
bool doorsNear(Ped me, Vehicle v, uint8_t was, uint8_t& open, uint8_t& broken) {
    __try {
        Vector3 at = entity_view::coords(me, FALSE), p = entity_view::coords(v, FALSE);
        const float dx = p.x - at.x, dy = p.y - at.y, dz = p.z - at.z;
        if (dx * dx + dy * dy + dz * dz > 10.f * 10.f) return false;  // the server's VEH_DOORS_REACH is a little more
        open = broken = 0;
        for (int i = 0; i < 6; ++i) {
            const uint8_t bit = static_cast<uint8_t>(1 << i);
            if (vehstate::doorOpen(gta::invoke<float>(0x098A5D55219FEBD4ull, v, i), (was & bit) != 0)) open |= bit;
            if (gta::invoke<BOOL>(0xFD52CBFD168644A9ull, v, i)) broken |= bit;  // IS_VEHICLE_DOOR_BROKEN
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool askBurnout(Vehicle v, bool& on) {
    __try {
        on = gta::invoke<BOOL>(0x03F9F3B7C0AFD657ull, v) != 0;  // IS_VEHICLE_IN_BURNOUT
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

const char* indicatorsText(uint8_t ind, bool tail = false) {
    if (!ind) return tail ? "" : "off";
    const char* t = ind == (vehstate::kIndicatorLeft | vehstate::kIndicatorRight) ? ", hazard lights"
                    : ind == vehstate::kIndicatorLeft                              ? ", left indicator"
                                                                                   : ", right indicator";
    return tail ? t : t + 2;
}

std::string partsText(const vehstate::State& s) {
    char b[240];
    const uint8_t ind = s.flags & (vehstate::kIndicatorLeft | vehstate::kIndicatorRight);
    const char* lights = !(s.flags & vehstate::kLightsKnown) ? "not read"
                         : (s.flags & vehstate::kHighBeams)  ? "high beams"
                         : (s.flags & vehstate::kLights)     ? "on"
                                                             : "off";
    std::snprintf(b, sizeof b, "doors open 0x%02X broken 0x%02X, tyres 0x%02X, windows gone 0x%02X, body %u engine %u, lights %s%s%s",
                  s.parts[0], s.parts[1], s.parts[2], s.parts[3], s.parts[4], s.parts[5], lights,
                  (s.flags & vehstate::kBurnout) ? ", burnout" : "", indicatorsText(ind, true));
    return b;
}

// ---- the node ------------------------------------------------------------------------------------
// A vehicle entity under this id is announced: what we knew of the id was another's (its nodes follow).
void forget(uint16_t net) {
    g_known.erase(net);
    g_copies.erase(net);
}

// Blown up in its driver's game (IS_ENTITY_DEAD on a vehicle: wrecked, burnt out).
bool isWreck(Vehicle v, bool& dead) {
    __try {
        dead = ENTITY::IS_ENTITY_DEAD(v) != FALSE;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// A copy blown up as its driver's was: loud, or quiet for a copy just made of a wreck (it blew up before we came).
bool blowUp(Vehicle v, bool quiet) {
    __try {
        ENTITY::SET_ENTITY_INVINCIBLE(v, FALSE);
        gta::invoke<void>(0x13A896288A231261ull, v, quiet ? FALSE : TRUE, quiet ? TRUE : FALSE, Entity{});  // EXPLODE_VEHICLE
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool g_wreckBroken = false;

// The copies in it are kept from its explosion: whether their players lived through it is told by their own games. One was
// killed here with its player flying on, and made again 1.8 s later (2026-12-26). Our own ped is not.
void keepRiders(uint16_t net, uint64_t now) {
    for (auto& [id, rm] : g_remotes)
        if (rm.kind == ENTITY_PLAYER && rm.vehNet == net && rm.spawned && !rm.dead && ENTITY::DOES_ENTITY_EXIST(rm.ped)) boom::keepFrom(rm.ped, now);
}

// The game makes the explosion of EXPLODE_VEHICLE up to 1.4 s later, where the vehicle is by then, and it goes along with
// it: two jets blown up in flight had 7 and 9 of them told to everyone as ours, the first 130 m on (2026-12-26).
constexpr uint64_t kBlowsMs = 6000;
void followBlast(Copy& c, uint64_t now) {
    if (!c.blewAt || now - c.blewAt > kBlowsMs) return;
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(c.v, FALSE);
    const float x = at.x - c.blewPos.x, y = at.y - c.blewPos.y, z = at.z - c.blewPos.z;
    if (x * x + y * y + z * z < 3.f * 3.f) return;
    c.blewPos = at;
    boom::theirs(at.x, at.y, at.z, now);
}
bool g_polishBroken = false;
uint64_t g_polishLogAt = 0;
uint32_t g_polishApplied = 0, g_polishErrors = 0;

// The horn, the convertible roof and the dirt (D6, D15, D17). the NativeDB's list has these natives unnamed; their names
// are rage.tools' (https://rage.tools, the same Xbox Series 1.0.2.1 build), and each was read in the exe before use:
// - _IS_PED_PRESSING_HORN (ped): the ped's player pressed control 0xC5 in the last 250 ms (game+0x4BE7370).
// - _PLAY_VEHICLE_HORN_FOR_DURATION (vehicle, ms): stops the horn, then sounds it for ms, or until stopped for -1
//   (game+0x4AA58D0: -1 is 1e8 s). _STOP_VEHICLE_HORN (vehicle) is the stop it starts with (game+0x158B360).
// - GET_CONVERTIBLE_ROOF_STATE (vehicle): 0 up; 2 down (what it answers for a roof with no animation running: flag 4
//   of +0x1C0, game+0x4EBF770). 1 and 3, while it moves, are GTA V's lowering and raising: not checked, so a moving
//   roof's state is logged. LOWER_CONVERTIBLE_ROOF and RAISE_CONVERTIBLE_ROOF (vehicle, at once).
// - GET_VEHICLE_DIRT_LEVEL (vehicle) -> 0..1 (+0xA4 of its drawable); SET_VEHICLE_DIRT_LEVEL (vehicle, 0..1) ignores
//   anything outside that (game+0x5E8B700).
constexpr uint64_t kPressingHorn = 0x379EC409C764E2E7ull, kHornFor = 0x73018455AC002583ull, kStopHorn = 0xF11E7CCD193A47CCull;
constexpr uint64_t kRoofState = 0xB0FD0B996326BA85ull, kLowerRoof = 0x2B04D92D74EB602Dull, kRaiseRoof = 0x7B979FB614C5499Eull;
constexpr uint64_t kGetDirt = 0x08DEC77710F86AAAull, kSetDirt = 0x116EA2F58A73CB9Full;
// A burning vehicle (D14). IS_ENTITY_ON_FIRE, START_ENTITY_FIRE and STOP_ENTITY_FIRE are named in the NativeDB's list.
// START_ENTITY_FIRE is RDR2's (entity, intensity, bone index, fire flags): its handler fills the game's fire request
// with the entity, the bone at +0x18 (the game's own caller puts -1 there: none), the intensity at +0x24 and the flags
// at +0x34 (game+0x3C231A0). STOP_ENTITY_FIRE (entity, bool, bool) passes both on to the fire's stop (game+0x3C226A0);
// false, false is the plainest.
constexpr uint64_t kOnFireNow = 0x31DA83C1E4283C8Eull, kStartFire = 0x5BB297DD3B238BE7ull, kStopFire = 0x3BF3E1677C6F8AE2ull;
constexpr float kFireIntensity = 1.0f;
bool roofDown(int state) { return state == 1 || state == 2; }
// GET_VEHICLE_DIRT_LEVEL reads the vehicle's drawable without checking it is there: guarded on its own, so a vehicle
// with none costs its dirt and not the rest.
bool readDirt(Vehicle v, float& dirt) {
    __try {
        dirt = gta::invoke<float>(kGetDirt, v);
        return dirt >= 0.f && dirt <= 1.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The mud, guarded the same way.
bool readMud(Vehicle v, float& mud) {
    __try {
        mud = vimp::gamehost::vehicle_mud({v.a, v.b});
        return mud >= 0.f && mud <= 1.f;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int g_roofSeen = -1;  // the last roof state read on our vehicle, logged when it changes
uint64_t g_hornSaidAt = 0;
// passenger.h locks a car's driver's door here for a moment while we get in by G; the car's lock
// status reads 11 meanwhile. That lock is ours alone: a car we own is not sent as locked for it (the lock status it
// had before is), or every copy of it was locked with SET_VEHICLE_DOORS_LOCKED 2 and stayed so.
Vehicle g_doorLockHere;
int g_doorLockWas = 1;

// GET_IS_VEHICLE_ENGINE_RUNNING (vehicle): bit 2 of the engine's flags at +0x10 (game+0x4AB1900), the bit that
// SET_VEHICLE_ENGINE_ON FALSE clears (game+0x5883D30).
constexpr uint64_t kEngineRuns = 0xD33613CFE552CF8Aull;
constexpr uint64_t kSetEngine = 0x3465D18749B305EBull;  // SET_VEHICLE_ENGINE_ON (vehicle, on, at once, not started again by itself)

// The landing gear (K5). GET_LANDING_GEAR_STATE (vehicle; game+0x4AB1680) and CONTROL_LANDING_GEAR (vehicle, order;
// game+0x4AB9EB0). In the exe order 1 and 3 give the gear the command that its states 1 and 3 come from, 0 and 2 the
// other one, 2 and 3 at once; state 0 is also what a vehicle with no gear reads.
constexpr uint64_t kGearState = 0xE0A329F24C24000Full, kGearOrder = 0xEA900015AEBAFFA7ull;

// The part of a vehicle that says how fully the game simulates it, by the vehicle's id (docs/ENGINE-ADDRESSES.md): at
// +0x28, 2 or 4 is a simplified form.
const GameFn kSimulation = {0x4DA0DF0, {0x89, 0xC8, 0x25, 0x00, 0x00, 0x3E, 0x00, 0x3D, 0x00, 0x00, 0x04, 0x00, 0x75, 0x34, 0x81, 0xE1}, "vehicle simulation"};

// 1: in a simplified form, 0: in full, -1: not known.
int simplified(Vehicle v) {
    if (!carFnsReady()) return -1;
    static int ok = -1;
    if (ok < 0) ok = headMatches(g_carBase, kSimulation) ? 1 : 0;
    if (!ok || !scriptLock()) return -1;
    int is = -1;
    __try {
        if (const uintptr_t car = carFn<uintptr_t (*)(const void*)>(2)(&v)) {
            const uint32_t id = *reinterpret_cast<const uint32_t*>(car + 0x9C);
            if (const uintptr_t s = reinterpret_cast<uintptr_t (*)(uint32_t)>(g_carBase + kSimulation.rva)(id))
                is = (*reinterpret_cast<const uint8_t*>(s + 0x28) & 6) != 0;
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { is = -1; }
    scriptUnlock();
    return is;
}

// Whether the copy of a vehicle being made has its engine on (vehstate::engineAtStart).
bool engineWanted(uint16_t net) {
    auto k = g_known.find(net);
    return vehstate::engineAtStart(k != g_known.end() && k->second.any, k == g_known.end() ? vehstate::State{} : k->second.st);
}

// S6/S7/S8 guarded native helpers (hashes verified against client/host/natives.h).
bool readPolish(Vehicle v, Ped me, vehstate::State& st, bool say = true) {
    if (g_polishBroken) return false;
    __try {
        if (pedInSeat(v, -1) == me && gta::invoke<BOOL>(kPressingHorn, me)) {
            st.flags2 |= vehstate::kHorn;
            if (nowMs() - g_hornSaidAt >= 5000) logf("veh polish: ours: horn pressed");
            g_hornSaidAt = nowMs();
        }
        float dirt = 0.f;
        if (readDirt(v, dirt)) st.dirt = static_cast<uint8_t>(dirt * vehstate::kDirtSteps + 0.5f);
        int roof = gta::invoke<int>(kRoofState, v);
        if (say && roof != g_roofSeen) {
            if (g_roofSeen >= 0 || roof) logf("veh polish: ours: convertible roof state %d (was %d)", roof, g_roofSeen);
            g_roofSeen = roof;
        }
        st.flags3 = roofDown(roof) ? vehstate::kRoofDown : 0;
        if (gta::invoke<BOOL>(kOnFireNow, v)) st.flags3 |= vehstate::kOnFire;
        st.flags2 |= vehstate::kBodyKnown;
        if (gta::invoke<BOOL>(0x2BD8340A7E0612F6ull, v)) st.flags |= vehstate::kSiren;        // IS_VEHICLE_SIREN_ON
        if (gta::invoke<BOOL>(0xC32047AEEAF9E21Bull, v)) st.flags2 |= vehstate::kSirenAudio;  // IS_VEHICLE_SIREN_AUDIO_ON
        // Until 0.3.9 this said only that we sat in it and that its engine was not wrecked.
        if (gta::invoke<BOOL>(kEngineRuns, v)) st.flags2 |= vehstate::kEngineOn;
        st.flags3 |= vehstate::kEngineKnown;
        float mud = 0.f;
        if (readMud(v, mud)) {
            st.mud = static_cast<uint8_t>(mud * vehstate::kDirtSteps + 0.5f);
            st.flags3 |= vehstate::kMudKnown;
        }
        if (vehstate::gearUp(gta::invoke<int>(kGearState, v))) st.flags3 |= vehstate::kGearUp;
        if (vimp::gamehost::vehicle_searchlight({v.a, v.b})) st.flags3 |= vehstate::kSearchlight;
        st.loose = vimp::gamehost::vehicle_parts_off({v.a, v.b}, vehstate::kLooseBones, vehstate::kLooseCount);
        int lockSt = v == g_doorLockHere ? g_doorLockWas : gta::invoke<int>(0xB0DB962C379802EBull, v);  // GET_VEHICLE_DOOR_LOCK_STATUS
        if (lockSt >= 2) st.flags2 |= vehstate::kDoorsLocked;
        if (pedread::in_vehicle(me, v)) {
            int idx = gta::invoke<int>(0x3F95236C1750883Bull);  // GET_PLAYER_RADIO_STATION_INDEX
            if (idx >= 0 && idx < 255 && vimp::gamehost::player_radio_on()) {
                st.radioStation = static_cast<uint32_t>(idx + 1);
                st.flags2 |= vehstate::kRadioKnown;
            }
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_polishBroken = true;
        ++g_polishErrors;
        logf("veh polish: off: readPolish failed (guarded)");
        return false;
    }
}

// The copy's siren. Until now it only got the police parts and SET_SIREN_WITH_NO_DRIVER, which lets a
// siren sound with no driver but turns none on: the others never saw or heard it. Read from the exe (VI's names for
// these are not known, so each is said by what it does):
// - IS_VEHICLE_SIREN_ON is the siren mode in bits 3-5 of the vehicle's byte +0x60 being non-zero (game+0x4AA6E70).
// - _0x23E82748BCEE97B8 (vehicle, mode 0..5, transition 0..2, time) is the one native that sets that mode
//   (game+0x4AA26A0 -> game+0x19B8100, which writes those bits): 0 off, 1 the default siren (the one the game falls back
//   to when a vehicle has not the asked one). Transition 0 and time 0: at once.
// - SET_VEHICLE_HAS_MUTED_SIRENS sets the vehicle's flag 0x23 (game+0x213B6B0), which is what IS_VEHICLE_SIREN_AUDIO_ON
//   reads as no sound (game+0x9ACD90): lights alone.
// Set when the copy's own siren differs from its driver's, at most every 1.5 s (so the game or the copy's driver
// turning it back is mended). Guarded with the rest of applyPolish.
constexpr uint64_t kSetSirenMode = 0x23E82748BCEE97B8ull;
void applySirenState(Copy& c, uint16_t net, const vehstate::State& st, uint64_t now) {
    bool lights = (st.flags & vehstate::kSiren) != 0;
    bool sound = lights && (st.flags2 & vehstate::kSirenAudio) != 0;
    bool on = gta::invoke<BOOL>(0x2BD8340A7E0612F6ull, c.v) != 0;                    // IS_VEHICLE_SIREN_ON
    bool heard = on && gta::invoke<BOOL>(0xC32047AEEAF9E21Bull, c.v) != 0;           // IS_VEHICLE_SIREN_AUDIO_ON
    if ((on == lights && heard == sound) || now - c.sirenAt < 1500) return;
    c.sirenAt = now;
    gta::invoke<void>(0xA8F21F3C1960BF50ull, c.v, lights && !sound ? TRUE : FALSE);  // SET_VEHICLE_HAS_MUTED_SIRENS
    if (on != lights) gta::invoke<void>(kSetSirenMode, c.v, lights ? 1 : 0, 0, 0);
    ++g_polishApplied;
    static int lines = 0;
    if (lines < 40) {
        ++lines;
        logf("veh polish: copy of vehicle %u: siren %s (it had it %s)%s", net, !lights ? "off" : sound ? "on with sound" : "on, lights alone",
             !on ? "off" : heard ? "on with sound" : "on, lights alone", lines == 40 ? " (last siren line)" : "");
    }
}

bool stopHorn(Vehicle v) {
    __try {
        gta::invoke<void>(kStopHorn, v);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The copy's roof and dirt, as its driver's (sent only by a client that reads them: kBodyKnown).
void applyBody(Ped me, Copy& c, uint16_t net, const vehstate::State& st, uint64_t now) {
    if (!(st.flags2 & vehstate::kBodyKnown)) return;
    float want = static_cast<float>(st.dirt) / vehstate::kDirtSteps;
    float have = 0.f;
    if (readDirt(c.v, have) && !(have >= want - 0.5f / vehstate::kDirtSteps && have <= want + 0.5f / vehstate::kDirtSteps)) {
        gta::invoke<void>(kSetDirt, c.v, want);
        ++g_polishApplied;
    }
    const float muddy = static_cast<float>(st.mud) / vehstate::kDirtSteps;
    if ((st.flags3 & vehstate::kMudKnown) && readMud(c.v, have) && std::fabs(have - muddy) > 0.5f / vehstate::kDirtSteps) {
        vimp::gamehost::set_vehicle_mud({c.v.a, c.v.b}, muddy);
        ++g_polishApplied;
        static int lines = 0;
        if (lines < 20) {
            ++lines;
            logf("veh polish: copy of vehicle %u: mud %.2f, as its driver's (was %.2f)", net, muddy, have);
        }
    }
    // On fire as its driver's: lit here when it is not burning, put out when its driver's is out and the fire is ours.
    bool burn = (st.flags3 & vehstate::kOnFire) != 0;
    bool burning = gta::invoke<BOOL>(kOnFireNow, c.v) != FALSE;
    if (burn && !burning && now - c.fireAt >= 3000) {
        c.fireAt = now;
        c.fireLit = true;
        gta::invoke<void>(kStartFire, c.v, kFireIntensity, -1, 0);
        ++g_polishApplied;
        logf("veh polish: copy of vehicle %u: on fire as its driver's", net);
    } else if (!burn && burning && c.fireLit) {
        c.fireLit = false;
        gta::invoke<void>(kStopFire, c.v, FALSE, FALSE);
        ++g_polishApplied;
        logf("veh polish: copy of vehicle %u: fire out as its driver's", net);
    }
    if (!burn && !burning) c.fireLit = false;
    const bool gearUp = (st.flags3 & vehstate::kGearUp) != 0;
    if (c.gear.busy(gearUp)) {
        const int state = gta::invoke<int>(kGearState, c.v);
        const Vector3 at = entity_view::coords(me, FALSE), p = entity_view::coords(c.v, FALSE);
        const float dx = p.x - at.x, dy = p.y - at.y, dz = p.z - at.z;
        const float away = std::sqrt(dx * dx + dy * dy + dz * dz);
        const int form = c.gear.held ? simplified(c.v) : -1;
        const uint64_t heldAt = c.gear.heldAt;
        const auto step = c.gear.step(gearUp, state, now - c.since < 5000, away < vehstate::GearWatch::kSeen, form, now);
        if (step.hold >= 0) vimp::gamehost::keep_vehicle_simulated({c.v.a, c.v.b}, step.hold == 1);
        if (step.order >= 0) {
            gta::invoke<void>(kGearOrder, c.v, step.order);
            ++g_polishApplied;
        }
        static int lines = 0;
        if ((step.order >= 0 || step.hold == 0) && lines < 60) {
            ++lines;
            const char* sim = form < 0 ? "not known" : form ? "simplified" : "full";
            if (step.order >= 0)
                logf("veh polish: copy of vehicle %u: landing gear %s%s (order %d, its state %d, simulation %s, %.0f m away)", net,
                     gearUp ? "up" : "down", step.order == 3 ? " at once" : "", c.gear.told, state, sim, away);
            else
                logf("veh polish: copy of vehicle %u: landing gear in state %d after %llu ms, simulation %s: held no more", net, state,
                     static_cast<unsigned long long>(now - heldAt), sim);
        }
    }
    const bool light = (st.flags3 & vehstate::kSearchlight) != 0;
    if ((light || c.searchlight.lit) && c.searchlight.set(light, vimp::gamehost::vehicle_searchlight({c.v.a, c.v.b}), now)) {
        vimp::gamehost::set_vehicle_searchlight({c.v.a, c.v.b}, light);
        ++g_polishApplied;
        static int lines = 0;
        if (lines < 20) {
            ++lines;
            logf("veh polish: copy of vehicle %u: searchlight %s as its pilot's (try %d)", net, light ? "on" : "off", c.searchlight.watch.tries);
        }
    }
    bool down = (st.flags3 & vehstate::kRoofDown) != 0;
    int roof = gta::invoke<int>(kRoofState, c.v);
    if (down == roofDown(roof) || now - c.roofAt < 2000) return;
    c.roofAt = now;
    BOOL atOnce = now - c.since < 5000 ? TRUE : FALSE;  // a copy just made has it as its driver's at once
    gta::invoke<void>(down ? kLowerRoof : kRaiseRoof, c.v, atOnce);
    ++g_polishApplied;
    static int lines = 0;
    if (lines < 20) {
        ++lines;
        logf("veh polish: copy of vehicle %u: roof %s%s (its state was %d)", net, down ? "lowered" : "raised", atOnce ? " at once" : "", roof);
    }
}

// SET_VEHICLE_INDICATOR_LIGHTS (vehicle, side, on): side TRUE the left, FALSE the right (kLeftVar, kRightVar).
// _0x88638E3B8C6873BA (vehicle, on): the hazard lights (kHazardVar). Before, the hazard lights were asked for as left
// and right, and turning the right one on put the left one out.
// Set when the copy's own reading differs from its driver's (the game may cancel them), at most twice a second.
constexpr uint64_t kSetIndicator = 0x1561A233A564614Aull, kSetHazards = 0x88638E3B8C6873BAull;
void applyIndicators(Copy& c, uint16_t net, uint8_t want, uint64_t now) {
    constexpr uint8_t both = vehstate::kIndicatorLeft | vehstate::kIndicatorRight;
    uint8_t have = 0;
    if (!readIndicators(c.v, have)) have = want && now - c.indicatorsAt >= 3000 ? uint8_t(0) : c.indicators;  // not readable: set again
    if (have == want || (want == c.indicators && now - c.indicatorsAt < 500)) return;
    if (want == both) {
        gta::invoke<void>(kSetHazards, c.v, TRUE);
    } else {
        if (have == both) gta::invoke<void>(kSetHazards, c.v, FALSE);
        if (want != vehstate::kIndicatorLeft) gta::invoke<void>(kSetIndicator, c.v, TRUE, FALSE);
        if (want != vehstate::kIndicatorRight) gta::invoke<void>(kSetIndicator, c.v, FALSE, FALSE);
        if (want) gta::invoke<void>(kSetIndicator, c.v, want == vehstate::kIndicatorLeft ? TRUE : FALSE, TRUE);
    }
    if (want != c.indicators) {
        ++g_polishApplied;
        static int lines = 0;
        if (lines < 40) {
            ++lines;
            logf("veh polish: copy of vehicle %u: indicators %s (it had %s)", net, indicatorsText(want), indicatorsText(have));
        }
    }
    c.indicators = want;
    c.indicatorsAt = now;
}

// The copy's engine as its owner's. Copies are made with it on, and a car whose owner had left it was then heard running
// for as long as it stood there: its owner's game never said that it was off.
void applyEngine(Ped me, Copy& c, uint16_t net, const vehstate::State& st, uint64_t now) {
    const bool want = (st.flags2 & vehstate::kEngineOn) != 0;
    if (!(st.flags2 & vehstate::kBodyKnown) || !(st.flags3 & vehstate::kEngineKnown)) {  // an older game's
        if (want == c.engineOn) return;
    } else {
        const bool runs = gta::invoke<BOOL>(kEngineRuns, c.v) != FALSE;
        if (!c.engine.set(want, runs, now < c.busyUntil || pedInSeat(c.v, -1) == me, now)) return;
        static int lines = 0;
        if (lines < 40) {
            ++lines;
            logf("veh polish: copy of vehicle %u: engine %s as its owner's (try %d)%s", net, want ? "on" : "off", c.engine.tries,
                 lines == 40 ? " (last engine line)" : "");
        }
    }
    gta::invoke<void>(kSetEngine, c.v, want ? TRUE : FALSE, TRUE, FALSE);
    c.engineOn = want;
    ++g_polishApplied;
}

void applyPolish(Ped me, Copy& c, uint16_t net, const vehstate::State& st, uint64_t now, bool body) {
    if (g_polishBroken || now - c.since < 1500) return;
    __try {
        // The horn sounds on the copy while its driver presses it. SET_HORN_ENABLED, used before, only allows a horn
        // and sounds none (and turning it off left the copy with no horn at all).
        bool wantHorn = (st.flags2 & vehstate::kHorn) != 0;
        if (wantHorn != c.horn) {
            if (wantHorn) gta::invoke<void>(kHornFor, c.v, -1);
            else gta::invoke<void>(kStopHorn, c.v);
            c.horn = wantHorn;
            ++g_polishApplied;
        }
        if (body) applyBody(me, c, net, st, now);
        applyIndicators(c, net, st.flags & (vehstate::kIndicatorLeft | vehstate::kIndicatorRight), now);
        applyEngine(me, c, net, st, now);
        bool wantAud = (st.flags2 & vehstate::kSirenAudio) != 0;
        if (wantAud != c.sirenAudio) {
            gta::invoke<void>(0x4691430DE010F97Cull, c.v, wantAud ? TRUE : FALSE);  // SET_SIREN_WITH_NO_DRIVER
            c.sirenAudio = wantAud;
            ++g_polishApplied;
        }
        applySirenState(c, net, st, now);
        bool wantLock = (st.flags2 & vehstate::kDoorsLocked) != 0;
        if (wantLock != c.locked) {
            gta::invoke<void>(0xF8A2AA2669087595ull, c.v, wantLock ? 2 : 1);  // SET_VEHICLE_DOORS_LOCKED
            c.locked = wantLock;
            ++g_polishApplied;
        }
        if (c.radio.set((st.flags2 & vehstate::kRadioKnown) ? st.radioStation : 0, now)) {
            const vimp::gamehost::EntityRef car{c.v.a, c.v.b};
            const uint32_t plays = c.radio.plays;
            const bool on = plays && vimp::gamehost::play_vehicle_radio(car, static_cast<int>(std::min(plays, 255u)) - 1);
            if (!on) vimp::gamehost::release_vehicle_radio(car);
            ++g_polishApplied;
            static int lines = 0;
            if (lines < 40) {
                ++lines;
                logf("veh polish: copy of vehicle %u: radio %s (station %u)", net, on ? "on as its driver's" : plays ? "not put on" : "off", plays);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_polishBroken = true;
        ++g_polishErrors;
        logf("veh polish: off: applyPolish failed (guarded)");
    }
}

// We joined again: other entities.
void reset() {
    g_known.clear();
    g_copies.clear();
    g_hitsIn.clear();
    g_doorsIn.clear();
    g_playerCar.clear();
    g_playerLeft.clear();
}

void onNode(uint16_t net, uint16_t version, const std::vector<uint8_t>& d) {
    vehstate::State st;
    if (!vehstate::read(d, st)) return;
    Known& k = g_known[net];
    if (st.preset && (!k.any || st.preset != k.st.preset)) logf("veh look: vehicle %u preset 0x%08X (its driver's)", net, st.preset);
    k.st = st;
    k.version = version;
    k.any = true;
}

void send(uint16_t net, Known& k, const vehstate::State& st) {
    k.st = st;
    k.any = true;
    k.sentAt = nowMs();
    Item it;
    it.kind = ITEM_NODE;
    it.net = net;
    it.node = vehstate::NODE_VEHSTATE;
    // Versions of their own, per vehicle: newer than what its last driver sent, whatever our other counter says.
    it.version = ++k.version;
    it.data = vehstate::data(st);
    g_relSend.push(it);
}

// ---- C12: windows and tyres broken on someone else's vehicle --------------------------------------------------
// A shot breaks a window or a tyre on the copy in our game only: its owner's game never knew, so the owner and everyone
// else kept seeing it whole. Now, with a server that answered HELLO_VEH_HITS, what broke on a copy right after we shot
// goes to its owner (KIND_VEH_HIT, through the server), whose game breaks it on the car itself (SMASH_VEHICLE_WINDOW,
// SET_VEHICLE_TYRE_BURST) and tells everyone in its VEHSTATE, as a window it broke itself.

// A vehicle our game moves: ours, or a car of the street we share (trafficsync.h).
struct Held { Vehicle veh; };
std::optional<Held> held(uint16_t net) {
    for (auto& [l, mv] : g_myVehicles)
        if (mv.net == net && ENTITY::DOES_ENTITY_EXIST(mv.veh)) return Held{mv.veh};
    std::vector<std::pair<uint16_t, Vehicle>> street;
    trafficsync::shared(street);
    for (const auto& [n, v] : street)
        if (n == net && ENTITY::DOES_ENTITY_EXIST(v)) return Held{v};
    return std::nullopt;
}

// A KIND_VEH_HIT for one of our vehicles (from the network, broken at the next step). At most 64 waiting.
void onHit(uint16_t net, uint8_t windows, uint8_t tyres, uint8_t engine, uint8_t tank) {
    if (g_hitsIn.size() < 64) g_hitsIn.push_back({net, windows, tyres, engine, tank});
}

void takeHits(uint64_t now) {
    if (g_hitsIn.empty()) return;
    std::vector<HitIn> in;
    in.swap(g_hitsIn);
    for (const HitIn& h : in) {
        if (tuningsync::blocked(h.net, now) || deformationsync::restoring(h.net)) {
            g_hitsIn.push_back(h);
            continue;
        }
        const std::optional<Held> mine = held(h.net);
        if (!mine) {
            logf("veh hits: vehicle %u: windows 0x%02X tyres 0x%02X broken by another player, but it is not one of ours here",
                 h.net, h.windows, h.tyres);
            continue;
        }
        int calls = breakOurs(mine->veh, h.windows & vehstate::kHitMask, h.tyres & vehstate::kHitMask, h.engine, h.tank);
        if (calls < 0) {
            logf("veh hits: vehicle %u: breaking them failed (guarded)", h.net);
            continue;
        }
        g_known[h.net].hitAt = now;
        // The first burst asked of a car does nothing, the next does (2026-12-26).
        if (h.tyres && calls > 0 && h.again < 3) g_hitsIn.push_back({h.net, 0, h.tyres, 0, 0, static_cast<uint8_t>(h.again + 1)});
        if (h.again) continue;
        logf("veh hits: ours (vehicle %u): windows 0x%02X tyres 0x%02X broken, engine -%u/250 tank -%u/250 by another player (%d calls)",
             h.net, h.windows, h.tyres, h.engine, h.tank, calls);
    }
}

// ---- D2: doors opened or shut on someone else's vehicle -------------------------------------------------------
// A door, the hood or the trunk moved on a copy moved in our game only: only the car's owner sends its doors. Now, with
// a server that answered HELLO_VEH_DOORS, it goes to the owner (KIND_VEH_DOORS), whose game moves the car's own door and
// tells everyone in its VEHSTATE. A car no one owns is given to whoever comes near it within a second.
void onDoors(uint16_t net, uint8_t moved, uint8_t open) {
    if (g_doorsIn.size() < 64) g_doorsIn.push_back({net, moved, open});
}

void takeDoors(uint64_t now) {
    if (g_doorsIn.empty()) return;
    std::vector<DoorsIn> in;
    in.swap(g_doorsIn);
    for (const DoorsIn& d : in) {
        const std::optional<Held> mine = held(d.net);
        if (!mine) continue;
        const int calls = moveDoors(mine->veh, d.moved & vehstate::kHitMask, d.open);
        g_known[d.net].hitAt = now;  // read and sent wherever we are, as a hit
        logf("veh doors: ours (vehicle %u): doors 0x%02X moved by another player, open 0x%02X (%d calls)", d.net, d.moved, d.open, calls);
    }
}

// Doors we moved on a copy that stands within 10 m, while nobody gets in or out of it and its own are not swinging.
void reportDoors(Ped me, uint16_t net, Copy& c, const vehstate::State& want, uint64_t now) {
    if (!g_srvVehDoors || !c.haveRead || now < c.busyUntil || now < c.partsAfter || now - c.since < 1500) return;
    if (now - c.doorsPutAt < 2500) return;
    auto f = g_remotes.find(net);
    if (f == g_remotes.end() || f->second.samples.empty()) return;
    const Pose& p = f->second.samples.back().second;
    if (std::hypot(p.vel[0], p.vel[1]) > 1.0f) return;  // a car that moves throws its own doors about
    uint8_t open = 0, broken = 0;
    if (!doorsNear(me, c.v, want.parts[vehstate::kDoorsOpen], open, broken)) return;
    broken |= want.parts[vehstate::kDoorsBroken];
    const uint8_t tell = c.doors.look(open, want.parts[vehstate::kDoorsOpen], broken);
    if (!tell) return;
    const uint8_t now6 = static_cast<uint8_t>(open & tell);
    sendBlob(KIND_VEH_DOORS, {static_cast<uint8_t>(net & 0xFF), static_cast<uint8_t>(net >> 8), tell, now6});
    logf("veh doors: vehicle %u: we moved doors 0x%02X on our copy, open 0x%02X: its owner is told", net, tell, now6);
}

// What the copy's engine and tank lost by us since the last look (vehstate::HurtWatch). False: a query failed.
bool lookHurt(Ped me, Copy& c) {
    __try {
        const vimp::gamehost::EntityRef v{c.v.a, c.v.b};
        const bool byUs = ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(c.v, me, TRUE, TRUE) != FALSE;
        c.engineHurt.look(vehstate::health(vimp::gamehost::vehicle_engine_health(v)), byUs);
        c.tankHurt.look(vehstate::health(vimp::gamehost::vehicle_tank_health(v)), byUs);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
bool g_hurtBroken = false;

// Within 3 s of our last shot, every 300 ms, each copy within 150 m (the server's VEH_HIT_REACH) is read: what broke
// on it that we did not put there and its owner does not say goes to its owner, once.
void reportHits(Ped me, uint16_t net, Copy& c, const vehstate::State& want, uint64_t now) {
    if (!g_srvVehHits || !c.haveRead || now - c.since < 1500 || now < c.partsAfter) return;
    const bool shooting = g_lastShotSent && now - g_lastShotSent <= 3000;
    // Its health is known before the first shot: looked at once a second while we do not shoot.
    if (!g_hurtBroken && now - c.hurtLookAt >= (shooting ? 300u : 1000u)) {
        c.hurtLookAt = now;
        if (!lookHurt(me, c)) {
            g_hurtBroken = true;
            logf("veh hits: engine and tank off: a vehicle query failed (guarded)");
        }
    }
    if (!shooting || now - c.hitScanAt < 300) return;
    c.hitScanAt = now;
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE), p = ENTITY::GET_ENTITY_COORDS(c.v, FALSE);
    float dx = p.x - at.x, dy = p.y - at.y, dz = p.z - at.z;
    if (dx * dx + dy * dy + dz * dz > 150.f * 150.f) return;
    uint8_t real[vehstate::kParts];
    if (!readParts(c.v, real)) return;
    const uint8_t w = vehstate::brokenHere(real[vehstate::kWindows], c.have.parts[vehstate::kWindows],
                                           want.parts[vehstate::kWindows], c.toldWindows);
    const uint8_t t = vehstate::brokenHere(real[vehstate::kTyres], c.have.parts[vehstate::kTyres], want.parts[vehstate::kTyres],
                                           c.toldTyres);
    const bool blast = boom::g_oursAt && now - boom::g_oursAt < vehstate::kBlastMs;
    const uint8_t engine = c.engineHurt.tell(blast), tank = c.tankHurt.tell(blast);
    if (!w && !t && !engine && !tank) return;
    c.toldWindows |= w;
    c.toldTyres |= t;
    sendBlob(KIND_VEH_HIT, {static_cast<uint8_t>(net & 0xFF), static_cast<uint8_t>(net >> 8), w, t, engine, tank});
    logf("veh hits: vehicle %u: we broke windows 0x%02X tyres 0x%02X, engine -%u/250 tank -%u/250 on our copy: its owner is told", net,
         w, t, engine, tank);
}

void dress(uint16_t net, Copy& c, uint32_t want, uint64_t now);

Copy& copyFor(uint16_t net, Vehicle vehicle, uint64_t now) {
    Copy& c = g_copies[net];
    if (!(c.v == vehicle)) {
        c = Copy{};
        c.v = vehicle;
        c.since = now;
    }
    return c;
}

// The vehicles whose pose we report: the one we are in, and those of ours within 30 m (the one just left). Sent
// when it changes, and every 15 s while it is not intact.
void ours(Ped me, uint64_t now) {
    takeHits(now);
    takeDoors(now);
    Vector3 at = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    for (auto& [local, mv] : g_myVehicles) {
        if (!mv.net || !ENTITY::DOES_ENTITY_EXIST(mv.veh)) continue;
        Vector3 c = ENTITY::GET_ENTITY_COORDS(mv.veh, FALSE);
        float dx = c.x - at.x, dy = c.y - at.y, dz = c.z - at.z;
        auto hk = g_known.find(mv.net);
        bool hit = hk != g_known.end() && hk->second.hitAt && now - hk->second.hitAt < 3000;  // sent wherever we are
        if (dx * dx + dy * dy + dz * dz > 30.f * 30.f && !hit && !pedread::in_vehicle(me, mv.veh)) continue;
        Known& k = g_known[mv.net];
        const bool fitting = tuningsync::blocked(mv.net, now);
        const bool restoring = fitting || deformationsync::restoring(mv.net);
        if (restoring && !k.any) continue;
        // Taking the wheel removes the car from g_remotes. Finish the previous
        // driver's base preset here if it had not yet run on the copy.
        if (mv.handed && fitting && g_look == 1 && k.st.preset)
            dress(mv.net, copyFor(mv.net, mv.veh, now), k.st.preset, now);
        vehstate::State st = k.st;  // what a part that is off or unreadable keeps
        uint32_t preset = 0;
        // A car handed to us keeps the preset it came with: our copy of it may not have taken it.
        if (!restoring && readPreset(mv.veh, preset) && preset && !(mv.handed && st.preset)) st.preset = preset;
        uint8_t parts[vehstate::kParts];
        if (!restoring && readParts(mv.veh, parts, st.parts[vehstate::kDoorsOpen])) {
            st.rolled = readRolled(mv.veh, parts[vehstate::kWindows], st.parts[vehstate::kWindows], st.rolled);
            std::memcpy(st.parts, parts, sizeof st.parts);
        }
        bool burning = false;
        askBurnout(mv.veh, burning);
        st.flags = burning ? vehstate::kBurnout : 0;
        bool lit = false, high = false;
        if (readLights(mv.veh, lit, high))
            st.flags |= vehstate::kLightsKnown | (lit ? vehstate::kLights : 0) | (high ? vehstate::kHighBeams : 0);
        uint8_t indicators = 0;
        if (readIndicators(mv.veh, indicators)) st.flags |= indicators;
        st.flight = mv.flies ? readFlight(mv.veh) : uint8_t(0);
        if (mv.flies) sayAircraftLights(mv.net, mv.veh, "our");
        if (!restoring && g_paint == 1) {
            uint32_t pri = 0, sec = 0;
            if (readPaint(mv.veh, pri, sec)) {
                st.paintPri = pri;
                st.paintSec = sec;
            }
        }
        st.flags2 = 0;
        st.radioStation = 0;
        bool dead = false;
        if (!restoring && !g_wreckBroken && isWreck(mv.veh, dead) && dead) st.flags2 |= vehstate::kWrecked;
        readPolish(mv.veh, me, st);
        if (restoring) {
            // Keep the last known body while still reporting lights, horn and locks.
            constexpr uint8_t body = vehstate::kWrecked | vehstate::kBodyKnown;
            st.flags2 = static_cast<uint8_t>((st.flags2 & ~body) | (k.st.flags2 & body));
            st.dirt = k.st.dirt;
            st.loose = k.st.loose;
            st.mud = k.st.mud;
            st.flags3 = static_cast<uint8_t>((k.st.flags3 & ~vehstate::kEngineKnown) | (st.flags3 & vehstate::kEngineKnown));
        }
        if (!(k.read == mv.veh)) {
            k.read = mv.veh;
            logf("veh state: ours (vehicle %u) first reading: %s, preset 0x%08X", mv.net, partsText(st).c_str(), st.preset);
        }
        bool changed = vehstate::differs(st, k.st);  // k.st starts intact, with no preset
        bool again = !vehstate::intact(k.st) && k.sentAt && now - k.sentAt >= 15000;
        if (!changed && !again) continue;
        if (st.preset != k.st.preset) logf("veh look: ours (vehicle %u) preset 0x%08X sent", mv.net, st.preset);
        if (changed && now - k.saidAt >= 1000) {
            k.saidAt = now;
            logf("veh state: ours (vehicle %u) sent: %s", mv.net, partsText(st).c_str());
        }
        send(mv.net, k, changed ? st : k.st);
    }
}

// The cars of the street our game shares (trafficsync.h). Only their model and poses went out: in the others' games each
// had a colour of its own and stayed dark and whole, whatever hit it. Now they are read as our vehicles are, a few at
// each step, and what changed is sent in the same node, which the copies already take.
constexpr size_t kStreetALook = 4;  // four times a second: 28 cars, the most one game shares, in under 2 s
bool g_streetOff = false;
uint16_t g_streetLast = 0;
uint32_t g_streetSent = 0;

void readStreet(Vehicle v, Ped me, vehstate::State& st) {
    uint32_t preset = 0;
    if (g_look == 1 && readPreset(v, preset) && preset) st.preset = preset;
    uint8_t parts[vehstate::kParts];
    if (readParts(v, parts, st.parts[vehstate::kDoorsOpen])) std::memcpy(st.parts, parts, sizeof st.parts);
    st.flags = 0;
    bool lit = false, high = false;
    if (readLights(v, lit, high))
        st.flags |= vehstate::kLightsKnown | (lit ? vehstate::kLights : 0) | (high ? vehstate::kHighBeams : 0);
    uint8_t indicators = 0;
    if (readIndicators(v, indicators)) st.flags |= indicators;
    uint32_t pri = 0, sec = 0;
    if (g_paint == 1 && readPaint(v, pri, sec)) {
        st.paintPri = pri;
        st.paintSec = sec;
    }
    st.flags2 = 0;
    st.radioStation = 0;
    bool dead = false;
    if (!g_wreckBroken && isWreck(v, dead) && dead) st.flags2 |= vehstate::kWrecked;
    readPolish(v, me, st, false);
    // The game locks some of its cars its own way: said, no one could take their copies.
    st.flags2 &= static_cast<uint8_t>(~vehstate::kDoorsLocked);
}

void street(Ped me, uint64_t now) {
    if (g_streetOff) return;
    std::vector<std::pair<uint16_t, Vehicle>> cars;
    trafficsync::shared(cars);
    if (cars.empty()) return;
    std::vector<uint16_t> nets;
    for (const auto& c : cars) nets.push_back(c.first);
    nets = vehstate::turns(std::move(nets), g_streetLast, kStreetALook);
    // One that others just hit is looked at each time: they wait to see it.
    for (const auto& c : cars) {
        auto k = g_known.find(c.first);
        if (k != g_known.end() && k->second.hitAt && now - k->second.hitAt < 3000 &&
            std::find(nets.begin(), nets.end(), c.first) == nets.end())
            nets.push_back(c.first);
    }
    for (const auto& [net, v] : cars) {
        if (std::find(nets.begin(), nets.end(), net) == nets.end() || !ENTITY::DOES_ENTITY_EXIST(v)) continue;
        if (tuningsync::blocked(net, now) || deformationsync::restoring(net)) continue;
        Known& k = g_known[net];
        vehstate::State st = k.st;
        // What fails on a car of the street turns this off, never the same for the players' cars.
        const auto was = std::make_tuple(g_look, g_lights, g_paint, g_partsBroken, g_polishBroken, g_wreckBroken);
        readStreet(v, me, st);
        if (was != std::make_tuple(g_look, g_lights, g_paint, g_partsBroken, g_polishBroken, g_wreckBroken)) {
            std::tie(g_look, g_lights, g_paint, g_partsBroken, g_polishBroken, g_wreckBroken) = was;
            g_streetOff = true;
            logf("veh state: the street's cars off: reading vehicle %u failed (guarded)", net);
            return;
        }
        if (k.any && !vehstate::differs(st, k.st)) continue;
        if (g_streetSent++ < 5 || g_streetSent % 100 == 0)
            logf("veh state: the street's vehicle %u sent: %s, preset 0x%08X (%u so far)", net, partsText(st).c_str(), st.preset, g_streetSent);
        send(net, k, st);
    }
}

// The preset on a copy: from 1.5 s after it was made, at most 3 tries 2 s apart.
void dress(uint16_t net, Copy& c, uint32_t want, uint64_t now) {
    if (!want || now - c.since < 1500) return;
    if (c.preset != want) {
        c.preset = want;
        c.tries = 0;
        c.said = false;
    }
    if (c.said || (c.tries && now - c.triedAt < 2000)) return;
    uint32_t have = 0;
    if (!readPreset(c.v, have)) return;
    if (have == want) {
        if (c.tries) logf("veh look: vehicle %u: preset 0x%08X applied (try %d)", net, want, c.tries);
        c.said = true;
        return;
    }
    if (c.tries >= 3) {
        c.said = true;
        logf("veh look: vehicle %u: preset 0x%08X refused after 3 tries (it has 0x%08X; another model made here?)", net, want, have);
        return;
    }
    ++c.tries;
    c.triedAt = now;
    // A preset may put parts back: they are read and put on again after it.
    c.haveRead = false;
    c.partsAfter = now + 500;
    // And its own paint: the driver's gets its tries again after it.
    c.paintTries = 0;
    c.paintAt = now;
    c.paintSaid = false;
    logf("veh look: vehicle %u has preset 0x%08X: applying 0x%08X (try %d)", net, have, want, c.tries);
    if (!applyPreset(c.v, want)) {
        g_look = 0;
        logf("veh look: off: _APPLY_VEHICLE_PRESET_BY_HASH failed (guarded)");
    } else {
        platesync::afterPreset(net, now);
        tuningsync::invalidate(net, now);
        deformationsync::invalidate(net, now);
    }
}

// The paint items on a copy: what differs from the copy's own reading, at most 3 tries 2 s apart for the same items (a
// model that refuses one is then left alone, instead of being fitted again four times a second for good).
void paintUp(uint16_t net, Copy& c, uint32_t pri, uint32_t sec, uint64_t now) {
    if (g_paint != 1 || (!pri && !sec) || now - c.since < 1500) return;
    if (c.paintPri != pri || c.paintSec != sec) {
        c.paintPri = pri;
        c.paintSec = sec;
        c.paintTries = 0;
        c.paintAt = 0;
        c.paintSaid = false;
    }
    if (c.paintAt && now - c.paintAt < 2000) return;
    uint32_t havePri = 0, haveSec = 0;
    readPaint(c.v, havePri, haveSec);
    if (!vehstate::paintDiffers(havePri, haveSec, pri, sec)) {
        if (c.paintTries && !c.paintSaid) {
            c.paintSaid = true;
            logf("veh paint: vehicle %u: items 0x%08X 0x%08X applied (try %d)", net, pri, sec, c.paintTries);
        }
        if (c.paintTries && now - c.paintAt >= 10000) {  // it held: a later loss gets its tries
            c.paintTries = 0;
            c.paintSaid = false;
        }
        return;
    }
    if (c.paintTries >= 3) {
        if (!c.paintSaid)
            logf("veh paint: vehicle %u: items 0x%08X 0x%08X refused after 3 tries (it has 0x%08X 0x%08X)", net, pri, sec, havePri, haveSec);
        c.paintSaid = true;
        return;
    }
    if (!hasModComp(c.v)) return;
    ++c.paintTries;
    c.paintAt = now;
    if (!putPaint(c.v, kPaint1, pri) || !putPaint(c.v, kPaint2, sec)) {
        g_paint = 0;
        logf("veh paint: off: fitting a paint item failed (guarded)");
    }
}

// Who gets in or out, for each copy: its doors are the animation's until 3 s after.
void watchBoarding(Ped me, uint64_t now) {
    auto busy = [now](uint16_t net) {
        auto f = g_copies.find(net);
        if (f != g_copies.end()) f->second.busyUntil = now + 3000;
    };
    for (auto& [pid, pr] : g_remotes) {
        if (pr.kind != ENTITY_PLAYER) continue;
        uint16_t& last = g_playerCar[pid];
        if (last != pr.vehNet) {
            if (last) g_playerLeft[pid] = last;
            busy(last);
            busy(pr.vehNet);
            last = pr.vehNet;
        }
        if (pr.board.phase == anim::P_BOARDING) busy(pr.board.veh);
        if (pr.board.phase == anim::P_LEAVING) {
            busy(g_playerLeft[pid]);
            // Still seated there: their copy opens the door as they get out, up to a second before they are. Taken for
            // ours, it went to the car's owner, whose game opened the door too, and the player could stay in the car.
            busy(last);
        }
        if (pr.haveMotion && now - pr.motionAt < 3000 && (pr.motion.bits & anim::MB_ENTERING)) busy(pr.motion.enterNet);
    }
    Vehicle ourTry;
    int seat = -3;
    if (!guardedEntering(me, ourTry, seat)) ourTry = Vehicle{};
    for (auto& [net, c] : g_copies) {
        if (!ENTITY::DOES_ENTITY_EXIST(c.v)) continue;
        bool weIn = pedread::in_vehicle(me, c.v) != FALSE;
        bool moved = c.seatsRead && weIn != c.weIn;
        c.weIn = weIn;
        for (int s = -1; s < 3; ++s) {
            Entity sits = pedInSeat(c.v, s);
            if (c.seatsRead && !(sits == c.seats[s + 1])) moved = true;
            c.seats[s + 1] = sits;
        }
        c.seatsRead = true;
        if (moved || (ourTry.valid() && ourTry == c.v)) c.busyUntil = now + 3000;
    }
}

// D11: the bumpers, wings, mirrors and other parts its owner's lost come off the copy too. They fall, as a door does, but
// on a copy just made they are gone from the start.
void looseUp(uint16_t net, Copy& c, uint16_t want) {
    const uint16_t todo = static_cast<uint16_t>(want & ~c.loose);
    c.loose |= want;
    if (!todo || g_polishBroken) return;
    int off = 0;
    __try {
        for (int i = 0; i < vehstate::kLooseCount; ++i)
            if (todo & 1 << i) off += vimp::gamehost::break_vehicle_part({c.v.a, c.v.b}, vehstate::kLooseBones[i], !c.partsSettled) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_polishBroken = true;
        ++g_polishErrors;
        logf("veh polish: off: taking a part off a copy failed (guarded)");
        return;
    }
    static int lines = 0;
    if (lines < 40) {
        ++lines;
        logf("veh polish: copy of vehicle %u: parts 0x%04X off as its owner's (%d taken off here%s)", net, todo, off,
             c.partsSettled ? "" : ", made so");
    }
}

// The parts and the burnout on a copy: only what differs from what we last put on it.
void repairAndBreak(Ped me, uint16_t net, Copy& c, const vehstate::State& want, uint64_t now) {
    if (now - c.since < 1500 || now < c.partsAfter) return;
    if (!g_partsBroken) {
        if (!c.haveRead) {
            if (!readParts(c.v, c.have.parts)) return;
            c.haveRead = true;
            c.rolled = readRolled(c.v, c.have.parts[vehstate::kWindows], 0, 0);
            c.loose = 0;  // looked at again, each on the vehicle itself
        }
        if (now >= c.busyUntil && vehstate::looseRepair(c.loose, want)) {
            c.have.parts[vehstate::kBody] = 0;  // so that it is repaired below, however little else was broken
            c.loose = 0;
        }
        // C12: what we told its owner of and it now says is broken was broken here already: nothing to put on.
        for (auto [k, told] : {std::pair<int, uint8_t*>{vehstate::kWindows, &c.toldWindows}, {vehstate::kTyres, &c.toldTyres}}) {
            c.have.parts[k] |= *told & want.parts[k];
            *told &= static_cast<uint8_t>(~want.parts[k]);
        }
        // A window we smashed that is still there (SMASH_VEHICLE_WINDOW did nothing on this vehicle): removed.
        if (c.smashCheck && now >= c.smashCheckAt) {
            uint8_t intact = 0;
            if (windowsIntact(c.v, c.smashCheck, intact) && intact) {
                removeWindows(c.v, intact);
                const uint64_t model = modelOf(c.v);
                g_noSmash.insert(model);
                logf("veh state: vehicle %u: windows 0x%02X did not smash: removed (model 0x%016llX: removed at once from now)",
                     net, intact, static_cast<unsigned long long>(model));
            }
            c.smashCheck = 0;
        }
        // The first burst asked of a car does nothing, the next does (2026-12-26): asked again until it takes.
        if (c.tyreCheckAt && now >= c.tyreCheckAt) {
            const int n = burstAgain(c.v, c.have.parts[vehstate::kTyres] & want.parts[vehstate::kTyres]);
            c.tyreCheckAt = n > 0 && ++c.tyreTries < 6 ? now + 200 : 0;
            if (n > 0) logf("veh state: vehicle %u: %d tyres had not burst: asked again (%d)", net, n, c.tyreTries);
        }
        // Rolled up again: only that, no repair.
        if (const uint8_t up = static_cast<uint8_t>(c.rolled & ~want.parts[vehstate::kWindows])) {
            c.rolled &= static_cast<uint8_t>(~up);
            c.have.parts[vehstate::kWindows] &= static_cast<uint8_t>(~up);
            if (rollWindows(c.v, up, false)) logf("veh state: vehicle %u: windows 0x%02X rolled up", net, up);
        }
        uint8_t to[vehstate::kParts];
        std::memcpy(to, want.parts, sizeof to);
        bool busy = now < c.busyUntil;
        if (busy) {  // a repair shuts the doors too: it waits as they do
            to[vehstate::kDoorsOpen] = c.have.parts[vehstate::kDoorsOpen];
            if (vehstate::needsRepair(c.have.parts, to)) std::memcpy(to, c.have.parts, sizeof to);
        }
        if (std::memcmp(to, c.have.parts, sizeof to) != 0) {
            const bool repaired = vehstate::needsRepair(c.have.parts, to);
            uint8_t smashed = 0;
            const bool smash = vehstate::smashLive(now - c.since) && !g_noSmash.count(modelOf(c.v));
            const bool engineSet = repaired || std::abs(to[vehstate::kEngine] - c.have.parts[vehstate::kEngine]) >= 8;
            if (engineSet && g_srvVehHits && !g_hurtBroken) lookHurt(me, c);  // what we shot off it since the last look
            int calls = putParts(c.v, c.have.parts, to, !c.partsSettled, smash, want.rolled, smashed, c.doorsFell);
            if (calls < 0) {
                g_partsBroken = true;
                logf("veh state: parts off: a vehicle setter failed (guarded)");
                return;
            }
            if (smashed) {
                c.smashCheck |= smashed;
                c.smashCheckAt = now + 1000;
            }
            if (to[vehstate::kTyres] & ~c.have.parts[vehstate::kTyres] || (repaired && to[vehstate::kTyres])) {
                c.tyreCheckAt = now + 100;
                c.tyreTries = 0;
            }
            const uint8_t down = want.rolled & to[vehstate::kWindows] & (repaired ? 0xFF : ~c.have.parts[vehstate::kWindows]);
            c.rolled = static_cast<uint8_t>((repaired ? 0 : c.rolled) | down);
            if (down) logf("veh state: vehicle %u: windows 0x%02X rolled down", net, down);
            if (engineSet) c.engineHurt.put(to[vehstate::kEngine]);
            if (repaired) c.tankHurt.put(250);
            if (repaired) {
                c.loose = 0;
                tuningsync::invalidate(net, now);
                deformationsync::invalidate(net, now);
                c.toldWindows = c.toldTyres = 0;  // whole again
            }
            if ((to[vehstate::kDoorsOpen] ^ c.have.parts[vehstate::kDoorsOpen]) || repaired) c.doorsPutAt = now;
            std::memcpy(c.have.parts, to, sizeof to);
            if (calls && now - c.saidAt >= 1000) {
                c.saidAt = now;
                logf("veh state: vehicle %u applied (%d calls): %s%s%s", net, calls, partsText(want).c_str(),
                     busy ? " (doors left: someone gets in or out)" : "", c.partsSettled ? "" : " (made so)");
            }
        }
        looseUp(net, c, want.loose);
        c.partsSettled = true;
    }
}

// The headlights and high beams on a copy: what differs from the copy's own reading, at most once a second and 3
// times for the same (if something keeps putting them back, it wins).
void lightUp(uint16_t net, Copy& c, uint8_t flags, uint64_t now) {
    const uint8_t want = flags & (vehstate::kLights | vehstate::kHighBeams);
    if (!(flags & vehstate::kLightsKnown) || now - c.since < 1500 || !vehstate::lightsDue(want, c.lightsWant, now, c.lightsAt)) return;
    bool lit = false, high = false;
    if (!readLights(c.v, lit, high)) return;
    const uint8_t have = (lit ? vehstate::kLights : 0) | (high ? vehstate::kHighBeams : 0);
    if (want != c.lightsWant) {
        c.lightsWant = want;
        c.lightsTries = 0;
        if (c.highHeld && !(want & vehstate::kHighBeams))
            logf("veh lights: vehicle %u high beams off again (put back on %d times meanwhile)", net, c.highAgain);
        c.highHeld = false;
    }
    if (want == have) {
        if (now - c.lightsAt >= 10000) c.lightsTries = 0;  // it held: a later change of ours gets its tries
        return;
    }
    if (c.lightsTries > 3) return;
    c.lightsAt = now;
    if (++c.lightsTries > 3) {
        logf("veh lights: vehicle %u keeps lights %d high %d against its driver's %d %d: left as it is", net, (int)lit, (int)high,
             (int)!!(want & vehstate::kLights), (int)!!(want & vehstate::kHighBeams));
        return;
    }
    if (!putLights(c.v, want & vehstate::kLights, want & vehstate::kHighBeams, (want ^ have) & vehstate::kLights,
                   (want ^ have) & vehstate::kHighBeams)) {
        g_lights = 0;
        logf("veh lights: off: SET_VEHICLE_LIGHTS or SET_VEHICLE_FULLBEAM failed (guarded)");
        return;
    }
    // Set and read back at once: they took, and what turns them off later is the game's own dipping.
    bool litNow = false, highNow = false;
    if ((want & vehstate::kHighBeams) && readLights(c.v, litNow, highNow) && highNow) {
        c.highHeld = true;
        c.highAgain = 0;
    }
    if (now - c.lightsSaidAt >= 1000) {
        c.lightsSaidAt = now;
        logf("veh lights: vehicle %u had lights %d high %d: putting %d %d (try %d)", net, (int)lit, (int)high,
             (int)!!(want & vehstate::kLights), (int)!!(want & vehstate::kHighBeams), c.lightsTries);
    }
}

// The lights for flying of a copy of a plane or a helicopter, as its pilot's.
void flightUp(uint16_t net, Copy& c, uint8_t want, uint64_t now) {
    if (!g_flight || now - c.since < 1500 || (!want && !c.flight.lit())) return;
    uint8_t on = 0, off = 0;
    c.flight.step(want, readFlight(c.v), now, on, off);
    if (!on && !off) return;
    putFlight(c.v, on, true, true);
    putFlight(c.v, off, false, false);
    sayAircraftLights(net, c.v, "the copy of an");
}

// The game dips the high beams of a car the player does not drive 0.75 to 1.25 s after they come on (its light logic,
// game+0x4EC4230). A copy's were given up on after 3 tries: they are put back on in the frame they go off instead.
void keepHighBeams() {
    if (g_lights != 1) return;
    for (auto& [net, c] : g_copies) {
        if (!c.highHeld) continue;
        auto f = g_remotes.find(net);
        if (f == g_remotes.end() || !f->second.spawned || !(f->second.ped == c.v) || !ENTITY::DOES_ENTITY_EXIST(c.v)) {
            c.highHeld = false;
            continue;
        }
        bool lit = false, high = false;
        if (!readLights(c.v, lit, high) || high) continue;
        ++c.highAgain;
        if (!putLights(c.v, true, true, false, true) || !readLights(c.v, lit, high) || !high) c.highHeld = false;
    }
}

void copies(Ped me, uint64_t now) {
    for (auto& [net, rm] : g_remotes) {
        if (rm.kind != ENTITY_VEHICLE || !rm.spawned || net >= 0xFF00 || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        copyFor(net, rm.ped, now);
    }
    // A copy that became ours (handed over) does not keep the horn its last driver was pressing.
    for (auto& [net, c] : g_copies) {
        if (!c.horn) continue;
        auto f = g_remotes.find(net);
        if (f != g_remotes.end() && f->second.spawned && f->second.ped == c.v) continue;
        if (ENTITY::DOES_ENTITY_EXIST(c.v)) stopHorn(c.v);
        c.horn = false;
    }
    // Its lights for flying are the game's again: it lights them for whoever flies it.
    for (auto& [net, c] : g_copies) {
        const uint8_t lit = c.flight.lit();
        if (!lit) continue;
        auto f = g_remotes.find(net);
        if (f != g_remotes.end() && f->second.spawned && f->second.ped == c.v) continue;
        c.flight = {};
        if (ENTITY::DOES_ENTITY_EXIST(c.v)) putFlight(c.v, lit, true, false);
    }
    // Nor is it held in full simulation for a gear that is its new pilot's.
    for (auto& [net, c] : g_copies) {
        if (!c.gear.held) continue;
        auto f = g_remotes.find(net);
        if (f != g_remotes.end() && f->second.spawned && f->second.ped == c.v) continue;
        c.gear = {};
        if (!g_polishBroken && ENTITY::DOES_ENTITY_EXIST(c.v)) vimp::gamehost::keep_vehicle_simulated({c.v.a, c.v.b}, false);
    }
    // Its radio is the game's again: whoever drives it tunes it.
    for (auto& [net, c] : g_copies) {
        if (!c.radio.plays) continue;
        auto f = g_remotes.find(net);
        if (f != g_remotes.end() && f->second.spawned && f->second.ped == c.v) continue;
        c.radio = {};
        if (!g_polishBroken && ENTITY::DOES_ENTITY_EXIST(c.v)) vimp::gamehost::release_vehicle_radio({c.v.a, c.v.b});
    }
    // Nor does it stay locked because its last driver's was. 12-17 test of 0.3.5-beta.3: a player jacked our car, got
    // out, and we could never get back in. His game sent it locked (its driver's door locked for a moment by G, see
    // g_doorLockHere), our copy was locked to match, and the server gave us the wheel back while it was: ours from then
    // on, nobody unlocked it and we sent it locked to everyone. A car that becomes ours is opened here.
    for (auto& [net, c] : g_copies) {
        if (!c.locked) continue;
        auto f = g_remotes.find(net);
        if (f != g_remotes.end() && f->second.spawned && f->second.ped == c.v) continue;
        c.locked = false;
        if (!ENTITY::DOES_ENTITY_EXIST(c.v)) continue;
        gta::invoke<void>(0xF8A2AA2669087595ull, c.v, 1);  // SET_VEHICLE_DOORS_LOCKED, 1: unlocked
        logf("veh polish: vehicle %u is no longer a copy: unlocked (it was locked as its last driver's)", net);
    }
    watchBoarding(me, now);
    for (auto& [net, c] : g_copies) {
        auto f = g_remotes.find(net);
        if (f == g_remotes.end() || !f->second.spawned || !(f->second.ped == c.v) || !ENTITY::DOES_ENTITY_EXIST(c.v)) continue;
        auto k = g_known.find(net);
        if (k == g_known.end() || !k->second.any) continue;
        if (g_look == 1) dress(net, c, k->second.st.preset, now);
        const vehstate::State& st = k->second.st;
        // A full equipment snapshot already contains the paint layers and police kit.
        // Preserve the old fallback when a peer has no usable snapshot.
        if (tuningsync::blocked(net, now) || deformationsync::restoring(net)) {
            if (!c.wrecked) {
                lightUp(net, c, st.flags, now);
                flightUp(net, c, st.flight, now);
                applyPolish(me, c, net, st, now, false);
            }
            continue;
        }
        const bool full = tuningsync::equipped(net);
        if (!full) paintUp(net, c, st.paintPri, st.paintSec, now);
        if (!full && (st.flags & vehstate::kSiren) && now - c.since >= 1500 && !c.sirenParts && hasModComp(c.v)) {
            applySiren(c.v);
            c.sirenParts = true;
        }
        bool wreck = (st.flags2 & vehstate::kWrecked) && !g_wreckBroken;
        if (wreck && !c.wrecked && now - c.since >= 1500) {
            c.wrecked = true;
            bool quiet = now - c.since < 3000;  // the copy was made of a wreck
            Vector3 at = ENTITY::GET_ENTITY_COORDS(c.v, FALSE);
            boom::theirs(at.x, at.y, at.z, now);  // its explosion here is not ours to tell
            c.blewAt = now;
            c.blewPos = at;
            keepRiders(net, now);
            if (!blowUp(c.v, quiet)) {
                g_wreckBroken = true;
                logf("veh state: wrecks off: EXPLODE_VEHICLE failed (guarded)");
            } else {
                logf("veh state: vehicle %u blew up in its driver's game: blown up here%s", net, quiet ? " (quietly: a wreck when made)" : "");
            }
        }
        if (!wreck) c.wrecked = false;
        if (c.wrecked) followBlast(c, now);
        if (c.wrecked) continue;  // a wreck is left as it is
        repairAndBreak(me, net, c, k->second.st, now);
        reportHits(me, net, c, k->second.st, now);
        reportDoors(me, net, c, k->second.st, now);
        lightUp(net, c, k->second.st.flags, now);
        flightUp(net, c, k->second.st.flight, now);
        applyPolish(me, c, net, k->second.st, now, true);
    }
    if (now - g_polishLogAt >= 60000) {
        if (g_polishLogAt && (g_polishApplied || g_polishErrors))
            logf("veh polish: applied %u, err %u", g_polishApplied, g_polishErrors);
        g_polishLogAt = now;
    }
}

// Four times a second.
void step(Ped me, uint64_t now) {
    if (g_myId < 0 || !me.valid() || !on()) return;
    keepHighBeams();
    if (now - g_lastStep < 250) return;
    g_lastStep = now;
    ours(me, now);
    street(me, now);
    copies(me, now);
}

}  // namespace vsync
