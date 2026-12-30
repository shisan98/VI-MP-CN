// PvP in the game: copies of other players that can be aimed at and hurt, our hits on them sent and
// the others' hits on us taken. The decisions that need no game are in combat.h (combat_test.exe).
// Included by vimp.cpp inside its namespace, after outfitsync.h. Log lines start "pvp:" and "combat:".
//
// - After WELCOME we send blob HELLO_COMBAT; a server that takes hits answers with its PvP rule. Until then (an
//   older server) copies stay as they were made: invincible, and nothing is sent.
// - Every player copy joins the civilians' relationship group (a story character's model comes up as
//   our ally, and the game will not let us aim at it), and can be hurt while the server's rule is not off.
// - A copy's health that drops to our shot, blow or car goes to the server as HIT (combat.h decides
//   whose drop it is; only drops of 2 or more that the game's damage record puts on us, or on our shot's line) and
//   is put back; a copy's health follows its player's (NODE_HEALTH). A HURT from the server is given to our own ped
//   with APPLY_DAMAGE_TO_PED, and set (SET_ENTITY_HEALTH) if it did not take.
// - Before reading a copy's damage record or setting its health, the ped's damage or health part is looked up with
//   the game's own lookup (its first 16 bytes checked against the dump): a far ped without it would take the game
//   down (ReVIved-MP's A112). An unhurt copy next to us has neither part, and still has to die with its player
//   (killCopy).
//
// Ported from gecko-vimp (https://github.com/Geckomacabre/vimp, commit c4a47fe), crates/vimp-asi/src/game.rs (`tame`,
// `set_health`, `apply_damage`, `damaged_by`) and crates/vimp-asi/src/pedguard.rs (the health part lookup at RVA
// 0x5049640), GPL-3.0-or-later, Copyright (c) the vimp contributors; and from ReVIved-MP
// (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182), client/src/game/dedicated.rs (notes A79 and A112, a hit
// on us set on our health), GPL-3.0-or-later, Copyright (c) the ReVIvedMP contributors.
// Changed: written in C++ for VI:MP's client; hits go through the server as blobs (docs/PROTOCOL.md, PvP) with its
// rule; only player copies are tracked.
// A blow taken is felt (`blowFelt`): the cry and the push are taken from Cookie Trainer
// (https://github.com/sn7d/Cookie-Trainer, commit 4dc049c, src/animals.cpp, `hit`: PLAY_PAIN and APPLY_FORCE_TO_ENTITY
// with its arguments), MIT, Copyright (c) 2026 Cookiecodes (third_party/licenses/Cookie-Trainer-LICENSE.txt).
// Changed: on our own ped when another player's blow comes as a HURT, away from their copy, with a smaller force.
#pragma once

void aimPoint(float out[3]);

namespace csync {

constexpr uint8_t KIND_HELLO_COMBAT = 16, KIND_HIT = 17, KIND_HURT = 18;
constexpr uint8_t PVP_OFF = 0, PVP_OPT_IN = 1, PVP_ON = 2, PVP_TEAMS = 3;
constexpr uint64_t kCivilians = 0xFFFFFFFFE884F9B9ull;  // joaat "CIV", as the game's scripts pass it
constexpr Hash kNoWeapon = 0x4C9EF866;                  // what APPLY_DAMAGE_TO_PED is given for none (gecko-vimp)

// The health part lookup (gecko-vimp's pedguard.rs; the dump has these bytes, checked 2026-12-11).
const GameFn kHealthPart = {
    0x5049640, {0xB8, 0x11, 0x05, 0x00, 0x00, 0x48, 0x8D, 0x15, 0x64, 0x5D, 0xB7, 0x05, 0xC4, 0xE2, 0x78, 0xF7}, "health part"};
constexpr int kFlagsPart = 1;   // kPedParts[1] in animsync.h: SET_ENTITY_HEALTH reads it on a ped without a check
constexpr int kDamagePart = 4;  // kPedParts[4] in animsync.h: what HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY reads

bool g_srv = false;      // the server answered HELLO_COMBAT
uint8_t g_rule = PVP_OFF;
bool g_said = false;     // the start line
int g_lookups = -1;      // -1 not checked, 0 the lookups are not the dump's (nothing on copies), 1 checked
uintptr_t g_base = 0;
int g_wounds = -1;       // the wounded mark (readWound): -1 not checked, 0 off, 1 checked

struct Track {
    Ped ped;             // the copy these are about (made again: all starts over)
    combat::HealthTrack health;
    int tamed = -1;      // -1 not yet, 0 invincible, 1 can be hurt, 2 made mortal to die with its player
    uint64_t lastShot = 0;
    Ped killedPed;       // the copy last killed for its player's death (logged once)
    bool noPartSaid = false;  // a shared person's copy without a health part: counted once
    float shotAt[3] = {0, 0, 0};  // where its player's last shot went (lastShot): who a hit came from (C5)
    combat::HitReact react;
    stun::Fire stunFire;  // our shots at it with the stun gun (C17)
    combat::LimpEnd limp;  // its copy limps and it does not
};
std::map<uint16_t, Track> g_tracks;

Track& track(uint16_t id, Ped ped) {
    Track& t = g_tracks[id];
    if (t.ped != ped) t = Track{ped, {}, -1, 0, {}, false, {0, 0, 0}, {}, {}, {}};
    return t;
}
combat::Blame g_blame;
combat::HurtCheck g_hurt;
// Damage the server's HURTs gave us since copyHitGuard last looked (APPLY_DAMAGE_TO_PED names the copy as the
// attacker: that loss is real and stays).
int g_hurtSinceGuard = 0;
combat::Lives g_lives;  // which life of ours this is: told in HEALTH (vimp.cpp), and only its hurts are taken
struct Counts { uint32_t hits = 0, damage = 0, hurts = 0, hurtSet = 0, noPart = 0, unheld = 0, tamed = 0, killed = 0, respawned = 0, underMin = 0, unconfirmed = 0, notThrown = 0,
                copyHitsUndone = 0, npcHits = 0, npcDamage = 0, npcNoPart = 0, reacts = 0, hurtsLate = 0, killedBare = 0, stands = 0; } g_n;
std::map<uint16_t, uint64_t> g_npcHitAt;  // a shared person's copy we hit last, and when (npcsync.h: it reacted here already)
constexpr uint64_t kRespawnMs = 1500;  // a copy dead here while its player lives is made again after this (gecko-vimp)
bool g_deathSaid = false;

bool pvpOn() { return g_srv && g_rule != PVP_OFF; }

const char* ruleName(uint8_t r) {
    switch (r) {
    case PVP_OFF: return "off";
    case PVP_OPT_IN: return "opt-in";
    case PVP_ON: return "on";
    case PVP_TEAMS: return "teams";
    default: return "?";
    }
}

// Log the first few of a kind, then every power of two.
bool often(uint32_t n) { return n <= 8 || (n & (n - 1)) == 0; }

bool lookupsOk() {
    if (g_lookups >= 0) return g_lookups == 1;
    g_base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    if (!g_base) { g_lookups = 0; logf("combat: no game image: copies' damage and health are left alone"); return false; }
    for (const GameFn* f : {&kHealthPart, &kPedParts[kFlagsPart], &kPedParts[kDamagePart]})
        if (!headMatches(g_base, *f)) {
            g_lookups = 0;
            logf("combat: the %s lookup at +0x%X is not what the dump has (%s): copies' damage and health are left alone",
                 f->what, f->rva, headText(g_base, f->rva).c_str());
            return false;
        }
    g_lookups = 1;
    return true;
}

// The ped has the part (looked up as the game does, by its id); false when it is not a ped or not this build.
bool hasPart(Ped p, const GameFn& f) {
    if (!lookupsOk()) return false;
    uint32_t id = pedId(p);
    if (!id || (id & 0x3E0000) != 0x60000) return false;
    using Fn = uint64_t (*)(uint32_t);
    __try { return reinterpret_cast<Fn>(g_base + f.rva)(id) != 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool hasHealth(Ped p) { return hasPart(p, kHealthPart); }
bool hasDamage(Ped p) { return hasPart(p, kPedParts[kDamagePart]); }
bool hasFlags(Ped p) { return hasPart(p, kPedParts[kFlagsPart]); }
// SET_ENTITY_HEALTH may be used on it. Nobody of the street has a health part until something hurts them, and the native
// makes it: for a person that works, for an animal the game hangs for good (24-12: every time without the part, and never
// in 6 with it).
bool healthSettable(Ped p) { return hasFlags(p) && (hasHealth(p) || PED::IS_PED_HUMAN(p)); }
// The other way to kill an animal: damage of no weapon, which gives most of them the part. Asked again until it is dead.
void killBareAnimal(Ped p) {
    __try { PED::APPLY_DAMAGE_TO_PED(p, 1000, -1, Entity{}, TRUE, 0); } __except (EXCEPTION_EXECUTE_HANDLER) {}
}
// The game may be asked who hurt it (combat.h recordReadable).
bool canAskWhoHurt(Ped p) { return combat::recordReadable(hasDamage(p), hasHealth(p), hasFlags(p)); }

// Our own ped's health, given or set.
void setHealth(Ped p, int h, Entity killer) { ENTITY::SET_ENTITY_HEALTH(p, std::max(0, h), killer, TRUE, TRUE); }

// ---- a copy left "wounded" by a blow ------------------------------------------------------------------------------
// Some blows (the move 0x003280C0, every time) wound a ped: the game marks it, and refuses every script order to it from
// then on (game+0x26EB8C0). The copy's health is put back, the mark is not: it stood still for the rest of its life. The
// game takes the mark off itself, for a ped that recovers, with game+0x3BB59C0(ped): marks off, health at the wounded
// level at least, its state worked out again. No native does: REVIVE_INJURED_PED wants a ped that is dead or dying, and
// goes elsewhere (game+0x4BE3EC0). Tried in the game on 23-12: with it a copy played 4 of 4 moves after the blow, 0 of 4
// without.
const GameFn kWoundFns[] = {
    {0x1B975D0, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x89, 0xCF, 0xE8, 0xA3, 0x05, 0x22, 0x03, 0x48, 0x89, 0xC6}, "wounded test"},
    // Inside that test: the health part's +0x20, its state at +0xA8, 4 while knocked out.
    {0x447A25, {0x48, 0x8B, 0x48, 0x20, 0x83, 0xB9, 0xA8, 0x00, 0x00, 0x00, 0x04, 0x74, 0x08, 0x8B, 0x40, 0x10}, "knocked-out state"},
    {0x3BB59C0, {0x56, 0x48, 0x83, 0xEC, 0x30, 0xC5, 0xF8, 0x29, 0x74, 0x24, 0x20, 0x48, 0x89, 0xCE, 0x8B, 0x89}, "end of a wound"},
};
bool woundsOk() {
    if (g_wounds >= 0) return g_wounds == 1;
    g_wounds = 0;
    if (!lookupsOk()) return false;
    for (const GameFn& f : kWoundFns)
        if (!headMatches(g_base, f)) {
            logf("combat: the %s at +0x%X is not what the dump has (%s): a copy that a blow leaves wounded stays so", f.what, f.rva,
                 headText(g_base, f.rva).c_str());
            return false;
        }
    g_wounds = 1;
    return true;
}
void woundsBroke(const char* what) {
    g_wounds = 0;
    logf("combat: %s faulted (guarded): a copy that a blow leaves wounded stays so from now on", what);
}
// `p` has a health part (hasHealth).
bool guardedWound(uint32_t id, combat::Wound& w) {
    __try {
        w.marked = (reinterpret_cast<uint32_t (*)(uint32_t)>(g_base + kWoundFns[0].rva)(id) & 0xFF) != 0;
        if (!w.marked) return true;
        const uint64_t part = reinterpret_cast<uint64_t (*)(uint32_t)>(g_base + kHealthPart.rva)(id);
        const uint64_t state = part ? *reinterpret_cast<const uint64_t*>(part + 0x20) : 0;
        w.out = state && *reinterpret_cast<const uint32_t*>(state + 0xA8) == 4;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
combat::Wound readWound(Ped p) {
    combat::Wound w;
    if (woundsOk() && !guardedWound(pedId(p), w)) {
        woundsBroke("reading a copy's wounds");
        return combat::Wound{};
    }
    return w;
}
bool guardedEndWound(uintptr_t ped) {
    __try {
        reinterpret_cast<void (*)(uintptr_t)>(g_base + kWoundFns[2].rva)(ped);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Its health stays as it was.
void endWound(uint16_t id, const Remote& rm) {
    const uintptr_t ped = resolveEntity(&rm.ped);
    if (!ped || !hasHealth(rm.ped)) return;
    const int h = ENTITY::GET_ENTITY_HEALTH(rm.ped);
    if (!guardedEndWound(ped)) return woundsBroke("ending a copy's wound");
    if (ENTITY::GET_ENTITY_HEALTH(rm.ped) != h) setHealth(rm.ped, h, Entity{});
    static uint32_t said = 0;
    if (often(++said)) logf("combat: player %u (%s): a blow left its copy wounded, its player is not: ended (%u so far)", id, rm.name.c_str(), said);
}

// ---- a copy that limps by itself ----------------------------------------------------------------------------------
// The game keeps how hurt a ped is apart from its health, a byte for each ped, and makes it limp at 1 and 2 (game+0x1FC75C0
// gives it to the walk's animations). A copy that takes a fall or a crash of its own gets its player's health back, not
// that. A player saw a copy limp on whose player walked well (2026-12-26), after it had lost 125 and 95 health by itself.
const GameFn kHurtFns[] = {
    // Inside game+0x4E23950, u8 (u32 pedId): these bytes hold where the table is.
    {0x4E2395C, {0x74, 0x0C, 0x48, 0x8B, 0x05, 0x73, 0xF8, 0xE0, 0x02, 0x0F, 0xB6, 0x04, 0x08, 0xC3, 0x31, 0xC0}, "how hurt a ped is"},
    {0x1FC7AF0, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0x48, 0x89, 0xCE, 0x8B, 0x89, 0x9C, 0x00, 0x00, 0x00, 0x89}, "setting how hurt a ped is"},
};
constexpr uint32_t kHurtRead = 0x4E23950;
int g_hurts = -1;  // -1 not checked, 0 off, 1 checked
bool hurtsOk() {
    if (g_hurts >= 0) return g_hurts == 1;
    g_hurts = 0;
    if (!lookupsOk()) return false;
    for (const GameFn& f : kHurtFns)
        if (!headMatches(g_base, f)) {
            logf("combat: %s at +0x%X is not what the dump has (%s): a copy that limps by itself goes on", f.what, f.rva,
                 headText(g_base, f.rva).c_str());
            return false;
        }
    g_hurts = 1;
    return true;
}
// -1: not known.
int readHurt(Ped p) {
    if (!hurtsOk() || !hasHealth(p)) return -1;
    const uint32_t id = pedId(p);
    __try { return static_cast<int>(reinterpret_cast<uint32_t (*)(uint32_t)>(g_base + kHurtRead)(id) & 0xFF); }
    __except (EXCEPTION_EXECUTE_HANDLER) { g_hurts = 0; return -1; }
}
bool guardedHurt(uintptr_t ped, int hurt) {
    __try {
        reinterpret_cast<void (*)(uintptr_t, int)>(g_base + kHurtFns[1].rva)(ped, hurt);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void endLimp(uint16_t id, const Remote& rm, int hurt) {
    const uintptr_t ped = resolveEntity(&rm.ped);
    if (!ped || !carFnsReady() || !scriptLock()) return;
    const bool ok = guardedHurt(ped, 0);
    scriptUnlock();
    if (!ok) g_hurts = 0;
    static uint32_t said = 0;
    if (!ok) logf("combat: ending a copy's limp faulted (guarded): off from now on");
    else if (often(++said))
        logf("combat: player %u (%s): its copy limped by itself (%d), its player does not: ended, now %d (%u so far)", id, rm.name.c_str(), hurt,
             readHurt(rm.ped), said);
}

constexpr uint64_t kOnlyDamagedByPlayer = 0xCF6A2BCFB8CA6797ull;  // SET_ENTITY_ONLY_DAMAGED_BY_PLAYER(entity, bool)

// ---- D1: copies that can be aimed at and hurt --------------------------------------------------------------------
// As the copy is made (trySpawn), and again for every copy when the server tells its rule.
// A shared person's copy (npcsync.h) too: it can be hurt while the server passes hits on people (vimp_npc_damage), and
// keeps its own group.
void tame(uint16_t id, Remote& rm) {
    bool npc = rm.kind == ENTITY_PED;
    if (id == kMirrorId || (rm.kind != ENTITY_PLAYER && !npc) || !rm.spawned) return;
    if (!ENTITY::DOES_ENTITY_EXIST(rm.ped)) return;
    int want = (npc ? npcsync::damage() : pvpOn()) ? 1 : 0;
    Track& t = track(id, rm.ped);
    if (t.tamed == want) return;
    if (t.tamed < 0 && !npc) PED::SET_PED_RELATIONSHIP_GROUP_HASH(rm.ped, static_cast<Hash>(kCivilians));
    if (want) {
        ENTITY::SET_ENTITY_INVINCIBLE(rm.ped, FALSE);
        ENTITY::SET_ENTITY_CAN_BE_DAMAGED(rm.ped, TRUE);
        ENTITY::SET_ENTITY_PROOFS(rm.ped, 0, FALSE);
        // Only what our own player does hurts it (shots, blows, explosions and the car it drives: each still counts,
        // 22-12). The others' shots and blows are shown here with real ones: a "0 damage" bullet took the weapon's own
        // damage and, at the head, the life of a copy whose player was alive. That player's health comes in the stream.
        if (!npc) gta::invoke<void>(kOnlyDamagedByPlayer, rm.ped, TRUE);
    } else {
        ENTITY::SET_ENTITY_INVINCIBLE(rm.ped, TRUE);
    }
    t.tamed = want;
    if (npc) return;  // people: "npcs:" says it once for all
    if (often(++g_n.tamed))
        logf("pvp: player %u (%s): copy in the civilians' group, %s (%u so far)", id, rm.name.c_str(),
             want ? "can be hurt" : "invincible (the server's PvP is off or not known)", g_n.tamed);
}

// ---- the server ---------------------------------------------------------------------------------------------------
void resetBursts();

// Copies in a wreck here, kept from its fire (combat::WreckShelter). Theirs, or our own with them aboard.
struct Sheltered {
    Entity ped{};
    combat::WreckShelter s;
};
std::map<uint16_t, Sheltered> g_sheltered;

// After WELCOME: say we report hits and take hurts.
void hello() {
    g_srv = false;
    g_rule = PVP_OFF;
    g_tracks.clear();
    g_sheltered.clear();
    resetBursts();
    g_hurt = combat::HurtCheck{};
    if (!g_said) {
        g_said = true;
        logf("pvp: our hits are the drops of 2+ the damage record puts on us, or on our shot's line (copies stay invincible "
             "until the server says its rule)");
    }
    sendBlob(KIND_HELLO_COMBAT, {});
}

// A blow taken (fists or a melee weapon) is felt: a cry of pain and a small push away from who hit us, as
// Cookie Trainer lands an animal's bite (PLAY_PAIN, APPLY_FORCE_TO_ENTITY). Both looked up first and guarded.
constexpr uint64_t kPlayPain = 0xFC75A31343651E99ull, kApplyForce = 0xCCC0F63B0EA170A2ull;
bool guardedPain(Ped me) {
    __try {
        gta::invoke<void>(kPlayPain, me, 1, 0.0f, FALSE, FALSE);  // PLAY_PAIN
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool guardedPush(Ped me, Vector3 force) {
    __try {
        gta::invoke<void>(kApplyForce, me, 1, force, Vector3{}, 0, FALSE, TRUE, TRUE, FALSE, TRUE);  // APPLY_FORCE_TO_ENTITY
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Whether a blow pushes this ped (combat::blowPushes).
bool onItsFeet(Ped p) {
    return combat::blowPushes(pedread::read(p, pedread::State::in_any_vehicle) != 0, pedread::read(p, pedread::State::ragdoll) != 0,
                              pedread::read(p, pedread::State::climbing) != 0, pedread::read(p, pedread::State::swimming) != 0);
}
void blowFelt(Ped me, Entity by, int dmg) {
    static int pain = -1, push = -1;  // -1 not looked up, 0 off, 1 on
    if (pain < 0) pain = vimp::gamehost::has_native({kPlayPain}) ? 1 : 0;
    if (push < 0) push = vimp::gamehost::has_native({kApplyForce}) ? 1 : 0;
    if (pain == 1 && !guardedPain(me)) {
        pain = 0;
        logf("combat: PLAY_PAIN faulted (guarded): no cry on a blow from now on");
    }
    if (push != 1 || !by.valid() || !onItsFeet(me)) return;
    Vector3 a = ENTITY::GET_ENTITY_COORDS(by, FALSE), b = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    float dx = b.x - a.x, dy = b.y - a.y, l = std::max(0.1f, std::sqrt(dx * dx + dy * dy));
    float f = dmg >= 40 ? 8.0f : 4.0f;  // a hard blow pushes harder
    Vector3 force{};
    force.x = dx / l * f, force.y = dy / l * f, force.z = f * 0.25f;
    if (!guardedPush(me, force)) {
        push = 0;
        logf("combat: APPLY_FORCE_TO_ENTITY faulted (guarded): no push on a blow from now on");
    }
}

// The armour on each body part of our ped, and setting a part back. the NativeDB's list calls the first VI_GET_PED_VITAL
// and has the second unnamed; rage.tools' names (_GET_PED_ARMOUR_ON_BODY_PART, _FORCE_SET_PED_ARMOUR_ON_BODY_PART)
// fit the exe: the getter reads part `part` of the ped's armour records and answers -1.0 when no piece is on it
// (game+0x4BEA900); the setter, with its last argument false, stores the value (game+0x4BE2490) and does nothing on a
// part with no piece. Guarded: a fault turns armour off and a hurt goes to health as before.
constexpr uint64_t kArmourOnPart = 0x8A0D044446E8FB87ull, kSetArmourOnPart = 0xD4074D363491668Full;
bool g_armourBroken = false;
bool readArmour(Ped me, float (&parts)[combat::kArmourParts]) {
    if (g_armourBroken) return false;
    __try {
        for (int i = 0; i < combat::kArmourParts; ++i) parts[i] = gta::invoke<float>(kArmourOnPart, me, i);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_armourBroken = true;
        return false;
    }
}
bool writeArmour(Ped me, const float (&parts)[combat::kArmourParts], const float (&was)[combat::kArmourParts]) {
    __try {
        for (int i = 0; i < combat::kArmourParts; ++i)
            if (parts[i] != was[i]) gta::invoke<void>(kSetArmourOnPart, me, parts[i], i, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        g_armourBroken = true;
        return false;
    }
}
// What of a HURT our armour takes (combat::absorb); the damage left for our health.
int armourTakes(Ped me, int dmg, uint16_t from) {
    float parts[combat::kArmourParts], was[combat::kArmourParts];
    if (!readArmour(me, parts)) return dmg;
    std::memcpy(was, parts, sizeof was);
    int left = combat::absorb(parts, dmg);
    if (left == dmg) return dmg;
    if (!writeArmour(me, parts, was)) {
        logf("combat: armour off: setting it faulted (guarded)");
        return dmg;
    }
    static uint32_t said = 0;
    if (often(++said))
        logf("combat: hurt by player %u: our armour took %d of %d (torso now %.0f; %u so far)", from, dmg - left, dmg, parts[1], said);
    return left;
}

// ---- the stun gun (C17, stun.h) ------------------------------------------------------------------------------------
// IS_PED_BEING_STUNNED (ped, int): 0, any stun. Down as a copy is put down (animsync.h): TASK_KNOCKED_OUT until told, then
// its duration set to 0 and the tasks cleared. Not "for good" (its last argument): seen in the game (24-12), we then lay on
// until something else cleared our tasks. Guarded: a fault ends stuns here, and a hurt stays a hurt.
stun::Down g_stun;
Ped g_stunPed{};
bool g_stunBroken = false;

void stunBroke(const char* what) {
    if (!g_stunBroken) logf("stun: %s faulted (guarded): the stun gun knocks no one down from now on", what);
    g_stunBroken = true;
}
bool readStunned(Ped p, bool& on) {
    __try {
        on = gta::invoke<BOOL>(0x4BEC7117B045331Cull, p, 0) != FALSE;  // IS_PED_BEING_STUNNED
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool stunOrder(Ped me, bool down) {
    __try {
        if (down) {
            TASK::TASK_KNOCKED_OUT(me, anim::kKnockedMs, FALSE);
        } else {
            gta::invoke<void>(0x1E908484004ADF5Cull, me, 0);  // _TASK_KNOCKED_OUT_SET_DURATION
            TASK::CLEAR_PED_TASKS(me, FALSE, FALSE);
        }
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Each frame: our own ped, stunned by another player.
void stunStep(Ped me, uint64_t now) {
    if (!g_stun.hitAt && !g_stun.downAt) return;
    bool able = me.valid() && me == g_stunPed && !ENTITY::IS_ENTITY_DEAD(me) && !pedread::read(me, pedread::State::in_any_vehicle);
    bool down = false;
    if (able && !g_stunBroken && !readStunned(me, down)) stunBroke("IS_PED_BEING_STUNNED");
    if (able) down = down || pedread::read(me, pedread::State::ragdoll) != FALSE;
    uint32_t left = g_stun.left;
    stun::Do what = g_stun.step(able, down, now);
    if (g_stun.left != left) logf("stun: the game put us down by itself (%u so far)", g_stun.left);
    if (what == stun::Do::None) return;
    if (what == stun::Do::PutDown && g_stunBroken) {
        g_stun = stun::Down{};
        return;
    }
    if (!stunOrder(me, what == stun::Do::PutDown)) stunBroke(what == stun::Do::PutDown ? "putting us down" : "getting us up");
    else logf("stun: %s", what == stun::Do::PutDown ? "we go down" : "we get up");
}
// One copy each frame: whether to tell its player that our stun gun reached it. `fired`: we fired it this frame.
bool stunTell(stun::Fire& f, Ped copy, bool fired, bool hitTold, uint64_t now) {
    if (g_stunBroken || (!fired && !f.shotAt)) return false;
    bool on = false;
    if (!readStunned(copy, on)) {
        stunBroke("IS_PED_BEING_STUNNED");
        return false;
    }
    if (fired && !g_blame.shots.empty()) {
        Vector3 c = ENTITY::GET_ENTITY_COORDS(copy, FALSE);
        const float at[3] = {c.x, c.y, c.z};
        const combat::Blame::Shot& s = g_blame.shots.back();
        f.shot(stun::offLine(s.from, s.to, at), on, now);
    }
    return f.step(on, hitTold, now);
}

// X8: thrown by another player's explosion (blast.h): down with that speed, as the copies are (animsync.h), then up.
blast::Down g_blast;
Ped g_blastPed{};
void blastThrow(Ped me, uint16_t from, int dmg, uint64_t now) {
    if (g_stunBroken || g_stun.downAt || pedread::read(me, pedread::State::in_any_vehicle)) return;
    Vector3 c = ENTITY::GET_ENTITY_COORDS(me, FALSE);
    const float at[3] = {c.x, c.y, c.z};
    float v[3];
    if (!boom::g_blasts.hurt(from, dmg, at, now, v)) return;
    if (ENTITY::IS_ENTITY_DEAD(me)) return;  // the game has it fall
    if (!stunOrder(me, true)) return stunBroke("putting us down");
    ENTITY::SET_ENTITY_VELOCITY(me, vec(v[0], v[1], v[2]));
    g_blast.start(now);
    g_blastPed = me;
    logf("blast: player %u's explosion throws us, %.1f m/s (%d damage)", from, std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]), dmg);
}
void blastStep(Ped me, uint64_t now) {
    if (!g_blast.at) return;
    const bool able = me.valid() && me == g_blastPed && !ENTITY::IS_ENTITY_DEAD(me) && !pedread::read(me, pedread::State::in_any_vehicle);
    if (g_blast.up(able, now) && !g_stun.downAt && !stunOrder(me, false)) stunBroke("getting us up");
}

void onHurt(const std::vector<uint8_t>& b, uint64_t now) {
    if (b.size() < 12) return;
    uint16_t from, dmg;
    uint64_t weapon;
    std::memcpy(&from, b.data(), 2);
    std::memcpy(&dmg, b.data() + 2, 2);
    std::memcpy(&weapon, b.data() + 4, 8);
    ++g_n.hurts;
    Ped me = pedread::local_ped();
    const int life = combat::lifeSaid(b, combat::kHitLifeAt);
    if (life >= 0 && me.valid() && life != g_lives.look(ENTITY::IS_ENTITY_DEAD(me) != 0)) {
        if (often(++g_n.hurtsLate)) logf("combat: hurt by player %u (%u damage) not taken: thrown at another life of ours (%u so far)", from, dmg, g_n.hurtsLate);
        return;
    }
    if (!me.valid() || ENTITY::IS_ENTITY_DEAD(me)) {
        if (often(g_n.hurts)) logf("combat: hurt by player %u (%u damage) not taken: we are dead", from, dmg);
        return;
    }
    gevents::g_own.hurt(from, static_cast<uint32_t>(weapon), dmg, now);  // gameEventTriggered
    Entity by{};
    auto f = g_remotes.find(from);
    if (f != g_remotes.end() && f->second.spawned && ENTITY::DOES_ENTITY_EXIST(f->second.ped)) by = f->second.ped;
    int before = ENTITY::GET_ENTITY_HEALTH(me);
    int left = armourTakes(me, dmg, from);  // the armour first (C16); 0: it took it all
    if (left > 0) {
        Hash w = static_cast<Hash>(weapon & 0xFFFFFFFFull);
        PED::APPLY_DAMAGE_TO_PED(me, left, -1, by, TRUE, w ? w : kNoWeapon);
        g_hurt.given(before, left, now);
    }
    g_hurtSinceGuard += std::max(0, left);
    uint32_t w32 = static_cast<uint32_t>(weapon & 0xFFFFFFFFull);
    bool blow = w32 && combat::isMelee(arm::normalize(w32));
    if (blow) blowFelt(me, by, dmg);
    else if (!stun::isStunGun(weapon)) blastThrow(me, from, dmg, now);
    if (stun::isStunGun(weapon) && !pedread::read(me, pedread::State::in_any_vehicle) && g_stun.hit(now)) {
        g_stunPed = me;
        logf("stun: player %u's stun gun reached us", from);
    }
    if (often(g_n.hurts))
        logf("combat: hurt by player %u (%s): %u damage, weapon 0x%llX%s, health %d before (%u so far)", from,
             f != g_remotes.end() ? f->second.name.c_str() : "?", dmg, (unsigned long long)weapon,
             blow ? " (a blow: felt)" : "", before, g_n.hurts);
}

// Blobs 16 and 18; false: not one of these.
bool onBlob(uint8_t kind, const std::vector<uint8_t>& b, uint64_t now) {
    if (kind == KIND_HELLO_COMBAT) {
        g_srv = true;
        g_rule = b.empty() ? PVP_ON : b[0];
        logf("pvp: the server takes hits; its rule is %s: copies %s", ruleName(g_rule),
             pvpOn() ? "can be hurt" : "stay invincible");
        for (auto& [id, rm] : g_remotes) tame(id, rm);
        return true;
    }
    if (kind == KIND_HURT) {
        onHurt(b, now);
        return true;
    }
    return false;
}

struct PendingBurst { Ped ped{}; burst::Pending shots; vehgun::Shot gun; };
std::map<uint16_t, PendingBurst> g_bursts;
struct BurstCounts { uint32_t submitted = 0, expired = 0, overflow = 0, invalidated = 0; } g_burstCounts;

void burstDrops(uint16_t id, unsigned dropped, uint32_t& total, const char* reason) {
    if (!dropped) return;
    const uint32_t before = total;
    total += dropped;
    // Report early examples and each power-of-two boundary, even when multiple slots drop together.
    if (before < 8 || (total ^ before) > before)
        logf("burst: player %u: %u extra shots skipped (%s; %u total)", id, dropped, reason, total);
}

void resetBursts() {
    for (const auto& item : g_bursts)
        burstDrops(item.first, item.second.shots.size(), g_burstCounts.invalidated, "session reset");
    g_bursts.clear();
}

void forget(uint16_t id) {
    g_tracks.erase(id);
    auto it = g_bursts.find(id);
    if (it != g_bursts.end()) {
        burstDrops(id, it->second.shots.size(), g_burstCounts.invalidated, "copy removed");
        g_bursts.erase(it);
    }
}

// ---- C5: a copy feels its player's hits ---------------------------------------------------------------------------
// Its player's health dropping (not by us) makes the copy cry (PLAY_PAIN) and flinch (_TOGGLE_PLAYER_PED_FLINCH, which
// costs it no health) from where the hit came from, when that is known: another player's copy whose last shot (within
// kReactShotMs) went within kReactShotM of it, or one within kReactReachM (a blow). Else from its front. A seated,
// climbing, swimming or fallen copy only cries. The natives are looked up and guarded as blowFelt does.
// The flinch's Vector3 is where the hit came from, a place and not a direction: the exe takes the ped's position from it
// (game+0x4BDE000) for the side it came from and how far off it was, less its last argument, and hands both to the ped's
// animation (game+0x43BF7C0). The place given is always kFlinchFromM off, as tried in the game.
// Before, the copy was pushed as a blow pushes our own ped. That hardly showed, and given with the flinch it stops
// it (measured on a standing copy, 12 of each: the flinch alone moved its upper body 25 cm or more 10 times, with the
// push 2), so the push is only for a game where the flinch is not there.
constexpr uint64_t kReactShotMs = 800;
constexpr float kReactShotM = 2.5f, kReactReachM = 2.2f, kFlinchFromM = 6.0f;
constexpr uint64_t kFlinch = 0xD4EBCC4AF61C873Aull;
bool guardedFlinch(Ped p, Vector3 from) {
    __try {
        gta::invoke<void>(kFlinch, p, from, 0.0f);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool pushAway(Ped p, const Vector3& v, const Vector3& from, int drop) {
    float dx = v.x - from.x, dy = v.y - from.y, l = std::max(0.1f, std::sqrt(dx * dx + dy * dy));
    float f = drop >= 40 ? 5.0f : 3.0f;  // softer than our own ped's: the copy is also being led to its player's pose
    Vector3 force{};
    force.x = dx / l * f, force.y = dy / l * f, force.z = f * 0.25f;
    return guardedPush(p, force);
}
// `p` (at `v`) flinches from a hit that came from `from` (null: from its front). False: the native faulted.
bool flinch(Ped p, const Vector3& v, const Vector3* from) {
    float h = ENTITY::GET_ENTITY_HEADING(p) * 0.01745329252f;
    float dx = -std::sin(h), dy = std::cos(h);
    if (from) {
        float x = from->x - v.x, y = from->y - v.y, l = std::sqrt(x * x + y * y);
        if (l > 0.01f) dx = x / l, dy = y / l;
    }
    Vector3 at = v;
    at.x += dx * kFlinchFromM, at.y += dy * kFlinchFromM;
    return guardedFlinch(p, at);
}

// Who a hit on `victim` (at `v`) came from: another copy (its position in `from`), or false when not known.
bool hitFrom(uint16_t victim, const Vector3& v, uint64_t now, Vector3& from) {
    float best = 1e9f;
    bool found = false;
    for (auto& [id, rm] : g_remotes) {
        if (id == victim || id == kMirrorId || rm.kind != ENTITY_PLAYER || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        Vector3 c = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE);
        float dist = std::hypot(c.x - v.x, c.y - v.y);
        auto t = g_tracks.find(id);
        bool shot = t != g_tracks.end() && t->second.lastShot && now - t->second.lastShot < kReactShotMs &&
                    std::hypot(t->second.shotAt[0] - v.x, t->second.shotAt[1] - v.y) < kReactShotM &&
                    std::fabs(t->second.shotAt[2] - v.z) < kReactShotM;
        float score = shot ? 0.0f : (dist < kReactReachM ? dist : 1e9f);  // a shot that went there first, then the nearest
        if (score < best) {
            best = score;
            from = c;
            found = true;
        }
    }
    return found;
}

void hitReact(uint16_t id, Remote& rm, Track& t, uint64_t now) {
    static int pain = -1, push = -1, bend = -1;  // -1 not looked up, 0 off, 1 on
    int owner = rm.haveHealth ? rm.health : 0;
    int drop = t.react.update(owner, rm.haveHealth && rm.dead, t.health.oursAt, now);
    if (!drop || ENTITY::IS_ENTITY_DEAD(rm.ped)) return;
    if (pain < 0) pain = vimp::gamehost::has_native({kPlayPain}) ? 1 : 0;
    if (push < 0) push = vimp::gamehost::has_native({kApplyForce}) ? 1 : 0;
    if (bend < 0) bend = vimp::gamehost::has_native({kFlinch}) ? 1 : 0;
    bool cried = false, pushed = false, flinched = false;
    if (pain == 1) {
        cried = guardedPain(rm.ped);
        if (!cried) {
            pain = 0;
            logf("react: PLAY_PAIN faulted on a copy (guarded): no cry on a copy's hit from now on");
        }
    }
    Vector3 v = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE), from{};
    bool known = hitFrom(id, v, now, from);
    bool busy = pedread::read(rm.ped, pedread::State::in_any_vehicle) || pedread::read(rm.ped, pedread::State::ragdoll) ||
                pedread::read(rm.ped, pedread::State::climbing) || pedread::read(rm.ped, pedread::State::swimming);
    bool still = busy || rm.stance != 0;
    if (bend == 1 && !busy) {
        flinched = flinch(rm.ped, v, known ? &from : nullptr);
        if (!flinched) {
            bend = 0;
            logf("react: _TOGGLE_PLAYER_PED_FLINCH faulted on a copy (guarded): no flinch on a copy's hit from now on");
        }
    }
    if (push == 1 && bend != 1 && known && !still) {
        pushed = pushAway(rm.ped, v, from, drop);
        if (!pushed) {
            push = 0;
            logf("react: APPLY_FORCE_TO_ENTITY faulted on a copy (guarded): no push on a copy's hit from now on");
        }
    }
    if (!often(++g_n.reacts)) return;
    const char* where = pushed ? ", pushed away from where the hit came from" : "";
    if (busy) where = " (seated, down, climbing or swimming)";
    else if (!known) where = " (where the hit came from is not known)";
    logf("react: player %u (%s) lost %d health (not by us): its copy %s%s%s (%u so far)", id, rm.name.c_str(), drop,
         cried ? "cries" : "does not cry", flinched ? ", flinches" : "", where, g_n.reacts);
}

void reactStep(uint64_t now) {
    static bool said = false;
    if (!said) {
        said = true;
        logf("react: on: a player's health dropping by %d or more, not by us, makes its copy cry and flinch from the hit",
             combat::kReactMinDrop);
    }
    for (auto& [id, rm] : g_remotes) {
        if (id == kMirrorId || rm.kind != ENTITY_PLAYER || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        hitReact(id, rm, track(id, rm.ped), now);
    }
}

// ---- D2: our hits on copies ---------------------------------------------------------------------------------------
// Its player died: the copy dies too. `hp`: it has the health part.
// A health or damage part that is missing does not mean a simplified far ped: the game gives them to a ped when
// something first needs them (a hit), so an unhurt copy next to us has neither. Waiting for the health part left a dead
// player's copy on its feet, 15 deaths of 15 filmed on 2026-12-23. SET_ENTITY_HEALTH makes the health part itself (its
// setter at +0x191D9B0), and with its last argument FALSE it does not go through the damage code: so health 1 that way
// first, then the kill as ever. What the native reads on any ped without a check is the flags part.
void killCopy(Ped ped, uint16_t id, bool hp) {
    if (!hp) {
        if (!hasFlags(ped)) return;  // simplified, far away: tried again next frame
        if (!healthSettable(ped)) return killBareAnimal(ped);
        ENTITY::SET_ENTITY_HEALTH(ped, 1, Entity{}, TRUE, FALSE);
        const bool given = hasHealth(ped);
        const char* what = given ? "given one, to die with its player" : "none given yet";
        if (often(++g_n.killedBare)) logf("death: player %u's copy had no health part: %s (%u so far)", id, what, g_n.killedBare);
        if (!given) return;
    }
    setHealth(ped, 0, Entity{});
}

// One copy as combat.h asks about it; its damage record and health only through its parts.
struct GameCopy : combat::CopyView {
    Ped ped, me;
    Vehicle car;
    uint16_t id = 0;
    bool dmg = false, hp = false;  // dmg: the game may be asked who hurt it
    bool quiet = false;  // a shared person's copy with no health part: no set, nothing said
    combat::Wound wound;  // as this frame found it
    bool falls = false;   // told to lie down, it does not yet
    bool knockedOut() override { return wound.out; }
    bool goesDown() override { return falls; }
    int maxHealth() override { return ENTITY::GET_ENTITY_MAX_HEALTH(ped, FALSE); }
    bool health(int& h) override { h = ENTITY::GET_ENTITY_HEALTH(ped); return true; }
    bool dead() override { return ENTITY::IS_ENTITY_DEAD(ped) != 0; }
    bool damagedByMe() override { return dmg && me.valid() && ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, me, TRUE, TRUE); }
    bool damagedByMyCar() override { return dmg && car.valid() && ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, car, TRUE, TRUE); }
    bool damagedByOther() override {
        if (!dmg) return false;
        for (auto& [n, o] : g_remotes)
            if (n != id && n != kMirrorId && (o.kind == ENTITY_PLAYER || o.kind == ENTITY_PED) && o.spawned && o.ped.valid() &&
                ENTITY::DOES_ENTITY_EXIST(o.ped) && ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(ped, o.ped, TRUE, TRUE))
                return true;
        return false;
    }
    void clearDamage() override { if (dmg) ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(ped); }
    void setHealth(int h) override {
        if (!hp) {
            if (quiet) return;
            if (often(++g_n.noPart)) logf("combat: a copy has no health part now: not set (%u so far)", g_n.noPart);
            return;
        }
        csync::setHealth(ped, h, Entity{});
    }
    void kill() override { killCopy(ped, id, hp); }
    bool pos(float out[3]) override {
        Vector3 c = ENTITY::GET_ENTITY_COORDS(ped, FALSE);
        out[0] = c.x, out[1] = c.y, out[2] = c.z;
        return true;
    }
};

// What we did this frame, for the blame.
// An attack or block button pressed in the last second: an answer to a blow that the player asked for. The names are V's,
// as INPUT_SPRINT answers in this build; the first presses go to the log.
bool attackPressed(uint64_t now) {
    static const char* const kNames[] = {"INPUT_ATTACK", "INPUT_ATTACK2", "INPUT_MELEE_ATTACK_LIGHT", "INPUT_MELEE_ATTACK_HEAVY",
                                         "INPUT_MELEE_ATTACK_ALTERNATE", "INPUT_MELEE_BLOCK", "INPUT_MELEE_ATTACK1",
                                         "INPUT_MELEE_ATTACK2", "INPUT_MELEE_ATTACK", "INPUT_MELEE_GRAPPLE"};
    constexpr int kCount = static_cast<int>(std::size(kNames));
    static Hash hashes[kCount]{};
    static uint64_t at = 0;
    static bool broken = false;
    static int last = 0, lines = 0;
    if (!hashes[0])
        for (int i = 0; i < kCount; ++i) hashes[i] = static_cast<Hash>(joaatName(kNames[i]));
    int bits = 0;
    for (int i = 0; i < kCount && !broken; ++i) {
        bool on = false;
        if (!guardedControl(hashes[i], on)) {
            broken = true;
            logf("combat: IS_CONTROL_PRESSED failed (guarded): the attack buttons are not read");
        }
        if (on) bits |= 1 << i;
    }
    if (bits) at = now;
    if (bits != last && bits && lines < 20) {
        ++lines;
        std::string names;
        for (int i = 0; i < kCount; ++i)
            if (bits & 1 << i) names += std::string(names.empty() ? "" : " ") + kNames[i];
        logf("combat: attack buttons down: %s%s", names.c_str(), lines == 20 ? " (last such line)" : "");
    }
    last = bits;
    return at && now - at <= 1000;
}

void noteMe(Ped me, uint64_t now) {
    const bool pressed = attackPressed(now);
    combat::Me m;
    m.ped = me.valid() && !ENTITY::IS_ENTITY_DEAD(me);
    if (m.ped) {
        Vector3 c = ENTITY::GET_ENTITY_COORDS(me, FALSE);
        m.pos[0] = c.x, m.pos[1] = c.y, m.pos[2] = c.z;
        m.weapon = arm::normalize(currentWeapon(me));
        m.inVehicle = pedread::read(me, pedread::State::in_any_vehicle) != 0;
        m.melee = g_melee.on;  // animsync.h: IS_PED_IN_MELEE_COMBAT, checked 10 times a second
        const MeleeNow our = meleeNow(me);
        m.blow = our.move && (!our.reaction || pressed);
        m.movesRead = g_meleeMoves == 1;
        if (pedread::read(me, pedread::State::shooting)) {
            m.shot = true;
            aimPoint(m.to);
            combat::muzzle(m.pos, m.to, m.from);
        }
        if (m.inVehicle) {
            Vehicle v = gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE) /* GET_VEHICLE_PED_IS_USING */;
            if (v.valid() && pedInSeat(v, -1) == me) {
                Vector3 vc = ENTITY::GET_ENTITY_COORDS(v, FALSE);
                m.driving = true;
                m.carPos[0] = vc.x, m.carPos[1] = vc.y, m.carPos[2] = vc.z;
                m.carSpeed = ENTITY::GET_ENTITY_SPEED(v);
            }
        }
    }
    g_blame.note(now, m);
}

// What a copy's own blows or car take from us here is given back. Their player's game reports its
// real hits (HIT, then the server's HURT); a fighting copy's TASK_COMBAT_PED and a copy's car also hit our ped here, which
// took it twice.
void copyHitGuard(Ped me, uint64_t now) {
    static int lastHp = -1;
    static Ped lastMe{};
    if (!me.valid()) {
        lastHp = -1;
        return;
    }
    if (me != lastMe) {  // a new ped of ours (respawned): its health is its own
        lastMe = me;
        lastHp = -1;
    }
    int hp = ENTITY::GET_ENTITY_HEALTH(me);
    bool dead = ENTITY::IS_ENTITY_DEAD(me) != 0;
    int real = g_hurtSinceGuard;  // the server's hurts: real, kept
    g_hurtSinceGuard = 0;
    if (lastHp > 0 && hp < lastHp - real && !dead) {
        for (auto& [id, rm] : g_remotes) {
            if (id == kMirrorId || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
            if (!ENTITY::HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY(me, rm.ped, TRUE, TRUE)) continue;
            int keep = lastHp - real;
            setHealth(me, keep, Entity{});
            ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(me);
            if (often(++g_n.copyHitsUndone))
                logf("combat: %s %u (%s) took %d health from us here: given back (its player's game reports its real hits; "
                     "%u so far)", rm.kind == ENTITY_VEHICLE ? "the copy of car" : "the copy of player", id, rm.name.c_str(),
                     keep - hp, g_n.copyHitsUndone);
            hp = keep;
            break;
        }
    }
    // A server's HURT names the copy as the attacker (APPLY_DAMAGE_TO_PED): that record is cleared, or any later loss
    // (a fall, the police) would read as the copy's and be given back.
    if (real > 0) ENTITY::CLEAR_ENTITY_LAST_DAMAGE_ENTITY(me);
    lastHp = dead ? -1 : hp;
    (void)now;
}

void shelterStep(uint16_t id, Remote& rm, Track& t, bool ownerDead, uint64_t now) {
    auto f = g_sheltered.find(id);
    bool inWreck = false, dead = false;
    if (rm.vehNet) {
        const Vehicle v = vehicleFor(rm.vehNet);
        inWreck = v.valid() && ENTITY::DOES_ENTITY_EXIST(v) && vsync::isWreck(v, dead) && dead;
    }
    if (f == g_sheltered.end()) {
        if (!inWreck) return;
        f = g_sheltered.emplace(id, Sheltered{}).first;
    }
    if (!(f->second.ped == rm.ped)) f->second = Sheltered{rm.ped, {}};  // made again
    const int turn = f->second.s.step(inWreck, ownerDead, now);
    if (turn > 0) {
        ENTITY::SET_ENTITY_INVINCIBLE(rm.ped, TRUE);
        static uint32_t said = 0;
        if (often(++said))
            logf("death: player %u (%s) lives on in wrecked vehicle %u: its copy is kept from the fire (%u so far)", id, rm.name.c_str(), rm.vehNet, said);
    } else if (turn < 0) {
        t.tamed = -1;
        tame(id, rm);
    }
    if (!f->second.s.on && !inWreck) g_sheltered.erase(f);
}

// Once a frame.
void burstStep(uint64_t now);

void step(Ped me, uint64_t now) {
    burstStep(now);
    copyHitGuard(me, now);
    // A HURT the game's damage did not take: set.
    if (me.valid()) {
        int want = g_hurt.due(ENTITY::GET_ENTITY_HEALTH(me), ENTITY::IS_ENTITY_DEAD(me) != 0, now, g_hurtSinceGuard);
        if (want >= 0) {
            setHealth(me, want, Entity{});
            if (often(++g_n.hurtSet)) logf("combat: the game did not take a hurt: our health set to %d (%u so far)", want, g_n.hurtSet);
        }
    }
    stunStep(me, now);
    blastStep(me, now);
    if (g_myId) reactStep(now);
    bool report = pvpOn();
    bool npcReport = npcsync::damage();  // hits on shared people's copies (npcsync.h)
    // What we did, for the blame: of our hits on copies, and of gameEventTriggered's on people (gameeventsync.h), which
    // needs no PvP.
    if (g_myId && (report || npcReport || scripts::gameEventsWanted())) noteMe(me, now);
    if (!g_myId) return;
    if (!g_deathSaid) {
        g_deathSaid = true;
        logf("death: a dead player's copy falls and stays down; a copy dead here while its player lives "
             "is made again after %u ms, after its player's respawn %d ms; a living player's copy is kept at "
             "%d health at least", static_cast<unsigned>(kRespawnMs), g_cfg.respawnMs, combat::Config{}.floor);
    }
    uint64_t weapon = 0;
    Vehicle car{};
    if (report || npcReport) {
        weapon = wsync::sendable(me, currentWeapon(me));
        if (pedread::read(me, pedread::State::in_any_vehicle)) car = gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE);  // GET_VEHICLE_PED_IS_USING
    }
    combat::Config cfg;
    cfg.report = cfg.mirror = report;
    cfg.death = true;
    cfg.respawnMs = kRespawnMs;
    cfg.respawnAfterDeathMs = static_cast<uint64_t>(g_cfg.respawnMs);
    // Our stun gun fired this frame (noteMe has just put the shot last).
    const bool stunFired = report && stun::isStunGun(g_blame.weapon) && !g_blame.shots.empty() && g_blame.shots.back().t == now;
    for (auto& [id, rm] : g_remotes) {
        bool npc = rm.kind == ENTITY_PED;
        if (id == kMirrorId || (rm.kind != ENTITY_PLAYER && !(npc && npcReport)) || !rm.spawned || !ENTITY::DOES_ENTITY_EXIST(rm.ped)) continue;
        cfg.report = cfg.mirror = npc ? npcReport : report;
        cfg.person = npc;
        Track& t = track(id, rm.ped);
        bool ownerDead = rm.haveHealth && rm.dead;
        if (!npc) shelterStep(id, rm, t, ownerDead, now);
        // About to be killed for its player's death: no longer invincible (it is made again, and tamed, when its player
        // lives again).
        if (ownerDead && !ENTITY::IS_ENTITY_DEAD(rm.ped) && t.tamed != 1) {
            ENTITY::SET_ENTITY_INVINCIBLE(rm.ped, FALSE);
            t.tamed = 2;
        }
        if (!ownerDead && t.tamed == 2) {  // its player lives and it did not die: as it was
            t.tamed = -1;
            tame(id, rm);
        }
        GameCopy g;
        g.ped = rm.ped;
        g.id = id;
        g.me = me;
        g.car = car;
        g.dmg = canAskWhoHurt(rm.ped);
        g.hp = hasHealth(rm.ped);
        if (g.hp) g.wound = readWound(rm.ped);
        // (Told by drive(), whose clock was read after ours this frame.)
        g.falls = rm.stance == 1 && now < rm.downToldAt + anim::kDownTakesMs && !pedread::read(rm.ped, pedread::State::ragdoll);
        if (npc && !g.hp) {
            // A shared person's copy the game gave no health part (12-12 test of 0.2.8-beta.1: most of them; the owner's
            // health was tried on them every pass, 1024 times in 45 s, and never held). Its owner's health is not put
            // on it, quietly; its own health still reads, so our hits on it still go to the owner (0.2.8-beta.2 left
            // these copies out altogether, hits included).
            if (!t.noPartSaid) {
                t.noPartSaid = true;
                if (often(++g_n.npcNoPart))
                    logf("npcs: person %u's copy has no health part: its owner's health is not put on it; our hits on it still count (%u copies so far)",
                         id, g_n.npcNoPart);
            }
            cfg.mirror = false;
            g.quiet = true;
        }
        int owner = rm.haveHealth ? rm.health : 0;
        combat::Outcome o = t.health.update(g, cfg, g_blame, owner, ownerDead, now, rm.life);
        if (o.nextLife) t.stunFire = stun::Fire{};
        if (o.killed && t.killedPed != rm.ped) {
            t.killedPed = rm.ped;
            if (often(++g_n.killed)) logf("death: player %u (%s) is dead: its copy falls and stays down (%u so far)", id, rm.name.c_str(), g_n.killed);
        }
        if (o.stands && often(++g_n.stands))
            logf("death: player %u (%s) is dead but its copy is still standing after %u ms (health part %d, damage part %d, %u so far)", id,
                 rm.name.c_str(), static_cast<unsigned>(combat::kStandsMs), g.hp ? 1 : 0, g.dmg ? 1 : 0, g_n.stands);
        if (o.respawn) {
            if (often(++g_n.respawned))
                logf("death: player %u (%s) is alive but its copy is dead here: made again (%u so far)", id, rm.name.c_str(), g_n.respawned);
            deletePed(rm);
            rm.nextSpawnTry = now;
            g_tracks.erase(id);
            continue;
        }
        const bool ownerDown = rm.stance == 1 || rm.ragdollSince;
        if (!npc && combat::endsWound(g.wound, owner, ownerDead, ownerDown) && !ENTITY::IS_ENTITY_DEAD(rm.ped)) endWound(id, rm);
        if (!npc && g.hp && rm.haveMotionShown) {
            const int hurt = readHurt(rm.ped);
            if (t.limp.step(hurt, (rm.motionShown.bits & anim::MB_INJURED) != 0, owner, ownerDead, ownerDown, now)) endLimp(id, rm, hurt);
        }
        // Drops the rule from before would have sent, left out by combat::Config::byMe (elaaabozak's VI-MP filter).
        if (o.underMin > 0 && often(++g_n.underMin))
            logf("combat: player %u (%s): its copy lost %d here, near us: NOT counted as our hit (under 2; %u so far)", id,
                 rm.name.c_str(), o.underMin, g_n.underMin);
        if (o.unconfirmed > 0 && often(++g_n.unconfirmed))
            logf("combat: player %u (%s): its copy lost %d here, near us: NOT counted as our hit (the game's damage record did not name "
                 "us and no shot of ours passed by; %u so far)", id, rm.name.c_str(), o.unconfirmed, g_n.unconfirmed);
        if (o.notThrown > 0 && often(++g_n.notThrown))
            logf("combat: player %u (%s): its copy lost %d here: NOT counted as our hit (our ped struck back by itself: no blow of "
                 "ours in the last %u ms; %u so far)", id, rm.name.c_str(), o.notThrown, static_cast<unsigned>(combat::kOwnBlowMs), g_n.notThrown);
        if (o.unheld && often(++g_n.unheld))
            logf("combat: player %u (%s): its health %d did not hold on the copy (%u so far)", id, rm.name.c_str(), owner, g_n.unheld);
        if (!npc && report && stunTell(t.stunFire, rm.ped, stunFired && !ownerDead, o.damage > 0, now)) {
            // It took no health to tell of: a HIT of 1 with the stun gun's hash.
            std::vector<uint8_t> body(12);
            uint16_t target = id, dmg = 1;
            uint64_t w = stun::kStunGun;
            std::memcpy(body.data(), &target, 2);
            std::memcpy(body.data() + 2, &dmg, 2);
            std::memcpy(body.data() + 4, &w, 8);
            combat::sayLife(body, rm.life);
            sendBlob(KIND_HIT, body);
            static uint32_t told = 0;
            if (often(++told)) logf("stun: our stun gun reached player %u (%s): told (%u so far)", id, rm.name.c_str(), told);
        }
        if (o.damage > 0 && npc) {
            // A shared person: to its owner through the server (NPC_HIT, the body of a HIT).
            std::vector<uint8_t> body(12);
            uint16_t target = id, dmg = static_cast<uint16_t>(o.damage);
            uint64_t w = o.byCar ? 0 : weapon;
            if (o.melee) w = combat::blowWeapon(w);
            std::memcpy(body.data(), &target, 2);
            std::memcpy(body.data() + 2, &dmg, 2);
            std::memcpy(body.data() + 4, &w, 8);
            sendBlob(28, body);  // KIND_NPC_HIT
            g_npcHitAt[id] = now;
            ++g_n.npcHits;
            g_n.npcDamage += dmg;
            if (often(g_n.npcHits))
                logf("npcs: hit person %u: %d damage by %s (%u hits, %u damage so far)", id, o.damage,
                     o.byCar ? "our car" : o.melee ? "our blow" : "our weapon", g_n.npcHits, g_n.npcDamage);
        } else if (o.damage > 0) {
            std::vector<uint8_t> body(12);
            uint16_t target = id, dmg = static_cast<uint16_t>(o.damage);
            uint64_t w = o.byCar ? 0 : weapon;
            if (o.melee) w = combat::blowWeapon(w);  // fists: the victim's game takes it as a blow (APPLY_DAMAGE_TO_PED, the flinch)
            std::memcpy(body.data(), &target, 2);
            std::memcpy(body.data() + 2, &dmg, 2);
            std::memcpy(body.data() + 4, &w, 8);
            combat::sayLife(body, rm.life);
            sendBlob(KIND_HIT, body);
            ++g_n.hits;
            g_n.damage += dmg;
            if (o.melee) g_ourBlows.hit(id, o.damage, now);
            if (often(g_n.hits))
                logf("combat: hit player %u (%s): %d damage by %s (%s; damage record named us: %s; %u hits, %u damage so far)", id,
                     rm.name.c_str(), o.damage, o.byCar ? "our car" : o.melee ? "our blow" : "our weapon", o.drops.c_str(), o.recorded ? "yes" : "no", g_n.hits, g_n.damage);
        }
        if (!t.health.settled()) continue;
        if (rm.frozen) {
            logf("melee: player %u (%s)'s copy starts no move since it was struck (%d missed): made again", id, rm.name.c_str(), rm.moveMisses);
            rm.frozenAt = now;
            deletePed(rm);
            rm.nextSpawnTry = now;
            g_tracks.erase(id);
        }
    }
}

// ---- D3: the others' shots, seen -----------------------------------------------------------------------------------
// A SHOOT event of a copy's player (where its shot went) fires a real bullet here, as ReVIved does (A78:
// the game ignores SET_PED_SHOOTS_AT_COORD for copies): from the copy's gun hand (0.5 m ahead, 0.2 m to the right,
// chest high) to that point, with no owner (a78-06: the game drops a bullet whose owner or ignored entity is a copy)
// and damage 0: muzzle flash, sound, tracer and impacts show here, and the hit is the shooter's to report (HIT/HURT).
// The copy turns to the shot. Not in a vehicle (the bullet would hit it).
constexpr Hash kDefaultGun = 0x2F824957;  // gecko-vimp's default when the copy's weapon is not known
struct ShotCounts { uint32_t played = 0, skipped = 0; } g_shots;

Entity vehicleOf(Ped p) {
    const vimp::gamehost::EntityRef v = vimp::gamehost::vehicle_of_ped({p.a, p.b});
    Entity e{};
    e.a = v.first, e.b = v.second;
    return e;
}

// A shot that is not shown: counted per copy with its reason (rm.sync), said in the summary and to the server.
void shotSkipped(uint16_t id, Remote& rm, ShotSkip why) {
    ++rm.sync.skipped;
    ++rm.sync.skippedNew;
    ++rm.sync.skipWhy[why];
    if (often(++g_shots.skipped))
        logf("shot: player %u (%s): a shot NOT shown: %s (%u not shown so far)", id, rm.name.c_str(), kShotSkipName[why], g_shots.skipped);
}

// Whether a shot with this weapon may be shown as a bullet of ours. Not a launcher's: "a bullet" of an RPG is a real
// rocket, which went off here and was told to the others as ours (1.0.2.1, 2026-12-22); its flight and its blast come
// on their own (EVENT_PROJECTILE, EVENT_EXPLOSION). IS_WEAPON_A_GUN is true for every firearm, and not for launchers,
// what is thrown, or blades. No weapon known: the default gun.
bool bulletWeapon(Hash w) {
    if (!w) return true;
    __try {
        return gta::invoke<BOOL>(0x114246A28FA41D68ull, w) != 0;  // IS_WEAPON_A_GUN
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return true;
    }
}

// Ours: a shot from the vehicle's own weapon says which and which way (vehgun.h). A plane's guns fire along its nose,
// whatever its pilot looks at; the others' where the camera looks.
bool readVehicleGun(Ped me, vehgun::Shot& s) {
    __try {
        const vimp::gamehost::EntityRef who{me.a, me.b};
        const uint32_t weapon = vimp::gamehost::vehicle_weapon_in_use(who);
        if (!arm::normalize(weapon)) return false;
        const Entity car = vehicleOf(me);
        if (!car.valid()) return false;
        if (!vimp::gamehost::vehicle_model_is_plane(static_cast<uint64_t>(ENTITY::GET_ENTITY_MODEL(car)))) {
            const Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD(), rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
            const float world[3] = {cam.x - std::sin(rot.z) * std::cos(rot.x) * vehgun::kFarM, cam.y + std::cos(rot.z) * std::cos(rot.x) * vehgun::kFarM,
                                    cam.z + std::sin(rot.x) * vehgun::kFarM};
            float local[3];
            vimp::gamehost::seen_from_vehicle({car.a, car.b}, world, local);
            if (!vehgun::wayTo(local, s.dir)) return false;
        }
        s.weapon = weapon;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void addVehicleGun(Ped me, std::vector<uint8_t>& shoot) {
    if (!pedread::read(me, pedread::State::in_any_vehicle)) return;
    vehgun::Shot s;
    if (!readVehicleGun(me, s)) return;
    vehgun::put(shoot, s);
    static uint32_t said = 0;
    if (++said <= 8 || (said & (said - 1)) == 0)
        logf("shot: ours from our vehicle's weapon 0x%08X, %.2f %.2f %.2f of it (%u so far)", s.weapon, s.dir[0], s.dir[1], s.dir[2], said);
}

// Theirs: fired from the copy of the vehicle, as it is here now. -1: the game failed, else the bone it left (vehgun::kBones),
// or kFromMiddle for a vehicle with none: the bullet passes its own car.
constexpr int kFromMiddle = 100;
int fireVehicleGun(Ped copy, const vehgun::Shot& s, Hash weapon, uint32_t shot, float from[3], float to[3]) {
    __try {
        const Entity car = vehicleOf(copy);
        if (!car.valid()) return -1;
        const vimp::gamehost::EntityRef v{car.a, car.b};
        const float far_[3] = {s.dir[0] * vehgun::kFarM, s.dir[1] * vehgun::kFarM, s.dir[2] * vehgun::kFarM};
        vimp::gamehost::from_vehicle_to_world(v, far_, to);
        const int bone = vehgun::barrel(vimp::gamehost::vehicle_bones(v, &vehgun::kBones[0][0], vehgun::kSets * vehgun::kInSet), shot);
        const Vector3 c = ENTITY::GET_ENTITY_COORDS(car, FALSE);
        const bool found = bone >= 0 && vimp::gamehost::vehicle_bone_at(v, vehgun::kBones[bone / vehgun::kInSet][bone % vehgun::kInSet], from) &&
                           std::fabs(from[0] - c.x) < 30.f && std::fabs(from[1] - c.y) < 30.f && std::fabs(from[2] - c.z) < 30.f;
        if (!found) {
            const float ahead[3] = {s.dir[0] * 2.f, s.dir[1] * 2.f, s.dir[2] * 2.f};
            vimp::gamehost::from_vehicle_to_world(v, ahead, from);
        }
        if (!std::isfinite(from[0] + from[1] + from[2] + to[0] + to[1] + to[2])) return -1;
        MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(vec(from[0], from[1], from[2]), vec(to[0], to[1], to[2]), 0, TRUE, weapon, Entity{}, TRUE,
                                                              -1.0f, FALSE, car, Entity{});
        return found ? bone : kFromMiddle;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// False: it could not, and the shot is shown as one from the hand.
bool vehicleShot(uint16_t id, Remote& rm, const vehgun::Shot& s, uint64_t now) {
    if (!bulletWeapon(s.weapon)) return true;  // a missile: its flight and its blast come on their own
    const Hash weapon = boom::g_rounds.explosive(s.weapon) ? kDefaultGun : s.weapon;
    static uint32_t shots = 0;
    float from[3] = {}, to[3] = {};
    const int bone = fireVehicleGun(rm.ped, s, weapon, shots++, from, to);
    if (bone < 0) return false;
    if (weapon == s.weapon) boom::g_rounds.fired(from, to, s.weapon, now);
    if (often(++g_shots.played))
        logf("shot: player %u (%s) fires its vehicle's weapon 0x%08X from %.1f %.1f %.1f (%s %d) towards %.1f %.1f %.1f (%u shown so far)", id, rm.name.c_str(),
             s.weapon, from[0], from[1], from[2], bone == kFromMiddle ? "no gun bone found" : "gun bone", bone, to[0], to[1], to[2], g_shots.played);
    return true;
}

void shotPlay(uint16_t id, Remote& rm, const float at[3], const vehgun::Shot& vehicleGun, uint64_t now) {
    // A shared person's too (npcsync.h): their game told them and the server passed them on, and none was ever shown.
    const bool person = rm.kind == ENTITY_PED;
    if (id == kMirrorId || (rm.kind != ENTITY_PLAYER && !person)) return;
    if (!rm.spawned) return shotSkipped(id, rm, SKIP_NO_COPY);
    static bool said = false;
    if (!said) {
        said = true;
        logf("shot: on: the others' shots fire a bullet of 0 damage from their copy");
    }
    Track& t = track(id, rm.ped);
    // A shot under 40 ms after the last is a flood (a client sends at most 8 a second); two shots that fall due in
    // the same slow frame are 120 ms apart on their player's clock and both shown.
    if (!ENTITY::DOES_ENTITY_EXIST(rm.ped)) return shotSkipped(id, rm, SKIP_NO_COPY);
    if (ENTITY::IS_ENTITY_DEAD(rm.ped)) return shotSkipped(id, rm, SKIP_DEAD);
    // A shot from a car (a drive-by) is shown too, passing through the copy's own car.
    bool inCar = pedread::read(rm.ped, pedread::State::in_any_vehicle) != 0;
    if (!std::isfinite(at[0]) || !std::isfinite(at[1]) || !std::isfinite(at[2])) return shotSkipped(id, rm, SKIP_BAD);
    if (rm.sync.lastShotT && tdiff(rm.sync.shotT, rm.sync.lastShotT) < 40) return shotSkipped(id, rm, SKIP_TOO_SOON);
    rm.sync.lastShotT = rm.sync.shotT ? rm.sync.shotT : 1;
    t.lastShot = now;
    std::memcpy(t.shotAt, at, sizeof t.shotAt);
    boom::g_causes.add(at, moved::kShotM, moved::kShotMs, false, now);
    ++rm.sync.shown;
    ++rm.sync.shownNew;
    Vector3 c = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE);
    float copy[3] = {c.x, c.y, c.z}, hand[3], h = 0;
    combat::gunHand(copy, at, hand, h);
    // The copy keeps its weapon up at the shot; a standing copy fires its own weapon (aimsync::shot).
    bool wasAiming = rm.aimState.on && rm.aimPed == rm.ped;
    Hash w = static_cast<Hash>(rm.weapon & 0xFFFFFFFFull);
    const bool bullet = bulletWeapon(w);
    if (inCar) {
        if (vehicleGun.weapon && vehicleShot(id, rm, vehicleGun, now)) return;
        if (!bullet) return;
        // No turning a seated ped, no aim order: from its hand (or its weapon's muzzle), its car left out of the way.
        Entity car = vehicleOf(rm.ped);
        Entity gun{};
        bool fromMuzzle = aimsync::muzzle(rm.ped, copy, at, hand, gun);
        if (!fromMuzzle) ++rm.sync.fromHand;
        MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(vec(hand[0], hand[1], hand[2]), vec(at[0], at[1], at[2]), 0, TRUE,
                                                              w ? w : kDefaultGun, Entity{}, TRUE, -1.0f, FALSE, car, Entity{});
        if (often(++g_shots.played))
            logf("shot: player %u (%s) fires from its car at %.1f %.1f %.1f, weapon 0x%08X (%u shown so far)", id, rm.name.c_str(), at[0],
                 at[1], at[2], w ? w : kDefaultGun, g_shots.played);
        return;
    }
    // In cover (stance 9) the copy comes up to fire its own weapon too, and goes back into cover after (aimsync.h
    // coverFrame). If it cannot, it is not turned: that would take it out of its cover task.
    bool covered = rm.stance == 9;
    if (person) {
        // It raises its weapon at the shot (aimsync::frame), and the bullet is ours. The weapon task's would be the
        // game's own, and what keeps our ped from it is for the players' copies (the group they are in).
        for (int i = 0; i < 3; ++i) rm.shotAt[i] = at[i];
        rm.shotAtWhen = now;
    } else if (aimsync::shot(id, rm, at, now)) {
        if (often(++g_shots.played))
            logf("shot: player %u (%s) fires at %.1f %.1f %.1f with its own weapon (%u shown so far)", id, rm.name.c_str(), at[0], at[1], at[2], g_shots.played);
        return;
    }
    if (!wasAiming && !covered) ENTITY::SET_ENTITY_HEADING(rm.ped, h);  // an aiming copy is turned by its aim order
    if (!bullet) return;
    // From the muzzle of the weapon in its hand, passing that weapon (gecko-vimp's copy_bullet); else the gun hand.
    Entity gun{};
    bool fromMuzzle = aimsync::muzzle(rm.ped, copy, at, hand, gun);
    if (!fromMuzzle) ++rm.sync.fromHand;
    Vector3 from = vec(hand[0], hand[1], hand[2]);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(from, vec(at[0], at[1], at[2]), 0, TRUE, w ? w : kDefaultGun, Entity{}, TRUE,
                                                          -1.0f, FALSE, gun, Entity{});
    if (often(++g_shots.played))
        logf("shot: player %u (%s) fires at %.1f %.1f %.1f, weapon 0x%08X, from %s %.1f %.1f %.1f (%u shown so far)", id, rm.name.c_str(),
             at[0], at[1], at[2], w ? w : kDefaultGun, fromMuzzle ? "the muzzle" : "the gun hand", hand[0], hand[1], hand[2], g_shots.played);
}

// C3 (burst.h): the shots a SHOOT stands for besides its own, fired as bullets of 0 damage from the copy's muzzle (or
// its gun hand), as shotPlay does, evenly over the time its player took for them, each where its player aims then
// (burst::shotTarget). One extra shot a frame at most.
void burstStart(uint16_t id, Remote& rm, int count, uint32_t gapMs, const float at[3], const vehgun::Shot& gun, uint64_t now) {
    if (id == kMirrorId || rm.kind != ENTITY_PLAYER) return;
    auto& pending = g_bursts[id];
    if (pending.ped != rm.ped) {
        burstDrops(id, pending.shots.size(), g_burstCounts.invalidated, "copy replaced");
        pending = PendingBurst{};
        pending.ped = rm.ped;
    }
    pending.gun = gun;
    burstDrops(id, pending.shots.push(count, gapMs, at, now), g_burstCounts.overflow, "queue full");
}

void burstShot(uint16_t id, Remote& rm, const float shootAt[3], const vehgun::Shot& vehicleGun, uint64_t now) {
    if (vehicleGun.weapon && pedread::read(rm.ped, pedread::State::in_any_vehicle) && vehicleShot(id, rm, vehicleGun, now)) {
        track(id, rm.ped).lastShot = now;
        ++g_burstCounts.submitted;
        return;
    }
    if (!bulletWeapon(static_cast<Hash>(rm.weapon & 0xFFFFFFFFull))) return;
    // Where its player aims now, as the copy's aim and facing have it (aimExtrapMs ahead), else the SHOOT's point.
    aim::Input ain;
    aim::inputFrom(arm::normalize(rm.weapon) != 0, rm.aiming, rm.aimAt, rm.aimAtWhen, rm.shotAt, rm.shotAtWhen, ain);
    const Vector3 c = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE);
    const float copy[3] = {c.x, c.y, c.z};
    float live[3] = {}, at[3];
    const bool haveLive = rm.aiming && aim::resolvedAt(ain, rm.aimPrev, rm.aimPrevWhen, now, g_cfg.aimExtrapMs,
                                                       g_rates.everyMs(syncrates::kAim), copy, live);
    burst::shotTarget(shootAt, haveLive, live, at);
    bool inCar = pedread::read(rm.ped, pedread::State::in_any_vehicle) != 0;
    float hand[3], h = 0;
    combat::gunHand(copy, at, hand, h);
    Entity gun{};
    aimsync::muzzle(rm.ped, copy, at, hand, gun);
    Entity ignore = inCar ? vehicleOf(rm.ped) : gun;
    Hash w = static_cast<Hash>(rm.weapon & 0xFFFFFFFFull);
    MISC::SHOOT_SINGLE_BULLET_BETWEEN_COORDS_IGNORE_ENTITY(vec(hand[0], hand[1], hand[2]), vec(at[0], at[1], at[2]), 0, TRUE,
                                                          w ? w : kDefaultGun, Entity{}, TRUE, -1.0f, FALSE, ignore, Entity{});
    Track& t = track(id, rm.ped);
    t.lastShot = now;
    std::memcpy(t.shotAt, at, sizeof t.shotAt);
    boom::g_causes.add(at, moved::kShotM, moved::kShotMs, false, now);
    if (often(++g_burstCounts.submitted))
        logf("shot: player %u (%s): one more shot of its burst at %.1f %.1f %.1f (%s; %u such shots so far)", id, rm.name.c_str(),
             at[0], at[1], at[2], haveLive ? "where it aims now" : "the SHOOT's point", g_burstCounts.submitted);
}

void burstStep(uint64_t now) {
    for (auto it = g_bursts.begin(); it != g_bursts.end();) {
        auto r = g_remotes.find(it->first);
        const bool live = r != g_remotes.end() && r->second.spawned &&
                          r->second.ped == it->second.ped && ENTITY::DOES_ENTITY_EXIST(r->second.ped) &&
                          !ENTITY::IS_ENTITY_DEAD(r->second.ped);
        if (!live) {
            burstDrops(it->first, it->second.shots.size(), g_burstCounts.invalidated, "copy or sync no longer active");
            it = g_bursts.erase(it);
            continue;
        }
        const auto next = it->second.shots.step(now);
        burstDrops(it->first, next.expired, g_burstCounts.expired, "playback deadline");
        if (next.fire) burstShot(it->first, r->second, next.at, it->second.gun, now);
        if (!it->second.shots.size()) it = g_bursts.erase(it);
        else ++it;
    }
}

// ---- D4: a dead player's copy stays down --------------------------------------------------------------------------
// drive() asks first: the copy of a dead player that is dead here gets no orders and is not put at its
// player's poses (it lies where it fell); the game's own death is left as it is.
bool holdDead(uint16_t id, Remote& rm) {
    return id != kMirrorId && rm.kind == ENTITY_PLAYER && rm.spawned && rm.haveHealth && rm.dead &&
           ENTITY::IS_ENTITY_DEAD(rm.ped);
}

}  // namespace csync
