// Wet, sweaty and bloody clothes (L14) and a player on fire (W2): grime.h has the rules and the node, grime_test.exe checks them. Ours: our wetness
// and whether we are bloody, sent while we are alive. Theirs: each copy is wetted, dried, bloodied and washed as its
// player is. The natives are named as rage.tools names them for this build, and each handler was read in the exe:
// the ped in the first 16 bytes of the arguments, the float or the hash in the next 8.
// The fire natives are the ones a burning car uses (vehsync.h, D14). They fault on their own: clothes go on without them.
// The log ("grime:"): the first wet and the first bloody turn of each player, and a native that faults.
#pragma once
#include "grime.h"

namespace grimesync {

constexpr uint64_t kGetWetness = 0x4C68AA237855126Aull;    // _GET_PED_WETNESS_AMOUNT (ped) -> float
constexpr uint64_t kSetWetHeight = 0x2DA8E55FBB349BB8ull;  // SET_PED_WETNESS_HEIGHT (ped, float)
constexpr uint64_t kSetWetness = 0x8F175D3406300A44ull;    // _SET_PED_WETNESS_AMOUNT (ped, float)
constexpr uint64_t kClearWet = 0x255BC181638DF889ull;      // CLEAR_PED_WETNESS (ped)
constexpr uint64_t kIsBloody = 0xE63EAC6E775AA9B4ull;      // _IS_BLOODY (ped) -> BOOL (NativeDB: _IS_ANIMAL_SKINNED)
constexpr uint64_t kClearBlood = 0x5A5BA7E8701DD98Aull;    // CLEAR_PED_BLOOD_DAMAGE (ped)
constexpr uint64_t kDamagePack = 0x7734F6C0B9206E78ull;    // APPLY_PED_DAMAGE_PACK (ped, hash, damage, mult)
constexpr uint64_t kIsOnFire = 0x31DA83C1E4283C8Eull;      // IS_ENTITY_ON_FIRE (entity) -> BOOL
constexpr uint64_t kLight = 0x5BB297DD3B238BE7ull;         // START_ENTITY_FIRE (entity, intensity, bone -1 none, flags)
constexpr uint64_t kPutOut = 0x3BF3E1677C6F8AE2ull;        // STOP_ENTITY_FIRE (entity, bool, bool)
constexpr uint32_t kBloodPack = 0xFA2CAD42u;               // the pack rage.tools saw make a ped bloody, with (0, 1)

struct Theirs {
    grime::State s;
    bool have = false;
    grime::Blood blood;
    grime::Fire fire;
    Ped ped{};
    uint64_t wetAt = 0, sweatAt = 0;
    bool saidWet = false, saidBloody = false;
};
std::unordered_map<uint16_t, Theirs> g_theirs;
grime::Sender g_sent;
bool g_broken = false;
bool g_fireBroken = false;
bool g_sweatBroken = false;

void broke(const char* what) {
    if (g_broken) return;
    g_broken = true;
    logf("grime: %s faulted (guarded): wet and bloody clothes are not shared", what);
}

void fireBroke(const char* what) {
    if (!g_fireBroken) logf("grime: %s faulted (guarded): players on fire are not shared", what);
    g_fireBroken = true;
}
bool readFire(Ped p, bool& on) {
    __try {
        on = gta::invoke<BOOL>(kIsOnFire, p) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool fireCopy(Ped p, grime::FireDo what) {
    __try {
        if (what == grime::FireDo::Light) gta::invoke<void>(kLight, p, 1.0f, -1, 0);
        else gta::invoke<void>(kPutOut, p, FALSE, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void sweatBroke(const char* what) {
    if (!g_sweatBroken) logf("grime: %s faulted (guarded): sweat is not shared", what);
    g_sweatBroken = true;
}
bool readSweat(Ped p, float& amount) {
    __try {
        amount = vimp::gamehost::ped::sweat({p.a, p.b});
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool sweatCopy(Ped p, float amount) {
    __try {
        vimp::gamehost::ped::set_sweat({p.a, p.b}, amount);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool readOurs(Ped me, grime::State& s) {
    __try {
        s.wet = grime::wetStep(gta::invoke<float>(kGetWetness, me));
        s.bloody = gta::invoke<BOOL>(kIsBloody, me) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool readCopy(Ped p, float& wet, bool& bloody) {
    __try {
        wet = gta::invoke<float>(kGetWetness, p);
        bloody = gta::invoke<BOOL>(kIsBloody, p) != 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool wetCopy(Ped p, grime::WetDo what, uint8_t step) {
    __try {
        if (what == grime::WetDo::Clear) {
            gta::invoke<void>(kClearWet, p);
        } else {
            gta::invoke<void>(kSetWetHeight, p, 1.0f);
            gta::invoke<void>(kSetWetness, p, grime::wetAmount(step));
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool bloodCopy(Ped p, grime::BloodDo what) {
    __try {
        if (what == grime::BloodDo::Clear) gta::invoke<void>(kClearBlood, p);
        else gta::invoke<void>(kDamagePack, p, kBloodPack, 0.0f, 1.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void ours(Ped me, uint64_t now) {
    if (g_myId < 0 || g_broken || !ENTITY::DOES_ENTITY_EXIST(me) || ENTITY::IS_ENTITY_DEAD(me)) return;
    grime::State s;
    if (!readOurs(me, s)) {
        broke("reading our wetness or blood");
        return;
    }
    if (!g_fireBroken && !readFire(me, s.onFire)) fireBroke("reading whether we burn");
    s.tellsFire = !g_fireBroken;
    float sweat = 0;
    if (!g_sweatBroken && !readSweat(me, sweat)) sweatBroke("reading our sweat");
    s.tellsSweat = !g_sweatBroken;
    if (s.tellsSweat) s.sweat = grime::wetStep(sweat);
    if (!g_sent.due(s, now)) return;
    pushNode(static_cast<uint16_t>(g_myId), grime::NODE_GRIME, grime::write(s));
    g_sent.done(s, now);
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
        if (g_broken || !t.have || rm.kind != ENTITY_PLAYER || !rm.spawned || rm.stale || rm.dead ||
            !ENTITY::DOES_ENTITY_EXIST(rm.ped))
            continue;
        if (!(t.ped == rm.ped)) {  // a new copy: its player's wetness and blood go on it again
            t.ped = rm.ped;
            t.wetAt = t.sweatAt = 0;
            t.blood.fresh();
            t.fire = grime::Fire{};
        }
        float wet = 0;
        bool bloody = false;
        if (!readCopy(rm.ped, wet, bloody)) {
            broke("reading a copy's wetness or blood");
            return;
        }
        grime::WetDo w = grime::wetFix(wet, t.s.wet);
        if (w != grime::WetDo::None && (!t.wetAt || now - t.wetAt >= grime::kFixMs)) {
            t.wetAt = now ? now : 1;
            if (!wetCopy(rm.ped, w, t.s.wet)) {
                broke("wetting a copy");
                return;
            }
        }
        float sweat = 0;
        if (t.s.tellsSweat && !g_sweatBroken && (!t.sweatAt || now - t.sweatAt >= grime::kFixMs)) {
            t.sweatAt = now ? now : 1;
            if (!readSweat(rm.ped, sweat)) sweatBroke("reading a copy's sweat");
            else if (grime::sweatFix(sweat, t.s)) {
                if (!sweatCopy(rm.ped, grime::wetAmount(t.s.sweat))) sweatBroke("setting a copy's sweat");
                static uint32_t told = 0;
                if (++told <= 20)
                    logf("grime: player %u (%s): its copy's sweat set to %d of %d (it had %.2f)", r->first, rm.name.c_str(), t.s.sweat, grime::kWetSteps, sweat);
            }
        }
        grime::BloodDo b = t.blood.step(bloody, now);
        if (b != grime::BloodDo::None && !bloodCopy(rm.ped, b)) {
            broke(b == grime::BloodDo::Clear ? "washing a copy's blood" : "putting blood on a copy");
            return;
        }
        if (g_fireBroken || !t.s.tellsFire) continue;
        bool burns = false;
        if (!readFire(rm.ped, burns)) {
            fireBroke("reading whether a copy burns");
            continue;
        }
        grime::FireDo f = t.fire.step(t.s.onFire, burns, now);
        if (f == grime::FireDo::None) continue;
        if (!fireCopy(rm.ped, f)) {
            fireBroke(f == grime::FireDo::Light ? "setting a copy on fire" : "putting a copy's fire out");
            continue;
        }
        static uint32_t said = 0;
        if (++said <= 40)
            logf("grime: player %u (%s): its copy is %s, as its player", r->first, rm.name.c_str(),
                 f == grime::FireDo::Light ? "set on fire" : "put out");
    }
}

// Each frame.
void step(Ped me, uint64_t now) {
    ours(me, now);
    theirs(now);
}

// A GRIME node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != grime::NODE_GRIME) return false;
    grime::State s;
    if (!grime::read(d, s)) return true;
    Theirs& t = g_theirs[from];
    if (s.wet && !t.saidWet) {
        t.saidWet = true;
        logf("grime: player %u is wet (%d of %d): its copy is wetted", from, s.wet, grime::kWetSteps);
    }
    if (s.bloody && !t.saidBloody) {
        t.saidBloody = true;
        logf("grime: player %u is bloody: its copy is bloodied", from);
    }
    t.s = s;
    t.have = true;
    t.blood.told(s.bloody);
    return true;
}

// After WELCOME: ours goes again to the new server.
void hello() { g_sent = grime::Sender{}; }

}  // namespace grimesync
