#include "ped.h"
#include "../host/natives.h"

#include <cstddef>

namespace vimp::gamehost::ped {

std::int32_t read(EntityRef ref, State state) {
    const Ped p{ref.first, ref.second};
    switch (state) {
    case State::ragdoll: return PED::IS_PED_RAGDOLL(p);
    case State::jumping: return PED::IS_PED_JUMPING(p);
    case State::falling: return PED::IS_PED_FALLING(p);
    case State::climbing: return PED::IS_PED_CLIMBING(p);
    case State::vaulting: return PED::IS_PED_VAULTING(p);
    case State::climbing_ladder: return PED::_IS_PED_CLIMBING_LADDER(p);
    case State::swimming: return PED::IS_PED_SWIMMING(p);
    case State::swimming_underwater: return PED::IS_PED_SWIMMING_UNDER_WATER(p);
    case State::ducking: return PED::IS_PED_DUCKING(p);
    case State::shooting: return PED::IS_PED_SHOOTING(p);
    case State::in_melee: return PED::IS_PED_IN_MELEE_COMBAT(p);
    case State::being_grappled: return PED::GET_PED_IS_BEING_GRAPPLED(p);
    case State::entering_vehicle: return PED::IS_PED_GETTING_INTO_A_VEHICLE(p);
    case State::in_any_vehicle: return PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE);
    }
    return 0; // unknown enum value: do not call the game
}

std::int32_t in_vehicle(EntityRef ped, EntityRef vehicle) {
    return PED::IS_PED_IN_VEHICLE({ped.first, ped.second}, {vehicle.first, vehicle.second}, FALSE, FALSE, FALSE);
}

std::uint32_t speech_context(EntityRef p) {
    return static_cast<std::uint32_t>(AUDIO::_0x56C92433B5671DD7(Ped{p.first, p.second}));
}
bool ambient_speech(EntityRef p) { return AUDIO::IS_AMBIENT_SPEECH_PLAYING(Ped{p.first, p.second}) != FALSE; }

// What PLAY_PED_AMBIENT_SPEECH_NATIVE (game+0x4BF3050) is given, as game+0x4C0D280 and game+0x2AAA9E0 read it. Every
// field is written over the default of the game's own record (its constructor, game+0x7D1E30), so each holds that
// default here; only the context is ours.
struct SpeechArgs {
    std::uint64_t unread = 0;
    std::uint64_t name = 0;          // the context as a script's string; none: the number below is used
    std::uint32_t context = 0;       // joaat without its last three steps
    std::int32_t variation = 0;      // 0: any of its recordings
    std::int32_t repeat = 0;         // read when over 0
    std::uint32_t voice = 0;         // 0: the ped's own
    std::int32_t volume = 0;
    std::int32_t priority = 4;
    std::int32_t option = 0;
    std::uint32_t listener[4] = {};  // whom it speaks to: no one
    std::uint8_t flag34 = 2, pad35[3] = {};  // 2: not said
    std::uint8_t flag38 = 2, pad39[3] = {};
    std::uint8_t flag3c = 2, flag3d = 1, flag3e = 1, flag3f = 0;
    std::uint32_t more[2] = {};
    std::uint64_t tail[4] = {};      // not read
};
static_assert(offsetof(SpeechArgs, name) == 8 && offsetof(SpeechArgs, context) == 8 + 0x08 && offsetof(SpeechArgs, voice) == 8 + 0x14);
static_assert(offsetof(SpeechArgs, listener) == 8 + 0x24 && offsetof(SpeechArgs, flag34) == 8 + 0x34);
static_assert(offsetof(SpeechArgs, flag3c) == 8 + 0x3C && offsetof(SpeechArgs, more) == 8 + 0x40);

bool say(EntityRef p, std::uint32_t unfinished_context) {
    SpeechArgs a;
    a.context = unfinished_context;
    return AUDIO::PLAY_PED_AMBIENT_SPEECH_NATIVE(Ped{p.first, p.second}, reinterpret_cast<Any>(&a)) != FALSE;
}


EntityRef current_target(EntityRef ped) {
    const auto t = PED::GET_CURRENT_TARGET_FOR_PED({ped.first, ped.second});
    return {t.a, t.b};
}
EntityRef local_ped() {
    const auto p = PLAYER::PLAYER_PED_ID();
    return {p.a, p.b};
}
std::int32_t local_player_index() { return PLAYER::GET_PLAYER_INDEX(); }

void place(EntityRef ped, float x, float y, float z) {
    Vector3 p{};
    p.x = x, p.y = y, p.z = z;
    ENTITY::SET_ENTITY_COORDS({ped.first, ped.second}, p, FALSE, FALSE, FALSE, FALSE, 0.0f);
}
void turn(EntityRef ped, float heading) { ENTITY::SET_ENTITY_HEADING({ped.first, ped.second}, heading); }
void hold(EntityRef ped, bool still) { ENTITY::FREEZE_ENTITY_POSITION({ped.first, ped.second}, still ? TRUE : FALSE); }
void ask_ground(float x, float y, float z) {
    Vector3 p{};
    p.x = x, p.y = y, p.z = z;
    STREAMING::REQUEST_COLLISION_AT_COORD(p);
}
std::int32_t stars(EntityRef ped) { return PLAYER::GET_PLAYER_WANTED_LEVEL({ped.first, ped.second}); }
void raise_stars(EntityRef ped, std::int32_t level) { PLAYER::VI_RAISE_PLAYER_WANTED_LEVEL({ped.first, ped.second}, level); }
void clear_stars(EntityRef ped) { PLAYER::CLEAR_PLAYER_WANTED_LEVEL({ped.first, ped.second}); }
// Read in the exe (1.0.2.1). SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE keeps 0 to 4 in three bits of the ped (+0xB08), and what the
// game asks before it takes somebody off a vehicle (game+0x5607D0) answers no for 1, and for 4 but in one case; 2 and 3
// change how hard a knock must be. Config flag 3 is what game+0x14E1A20 looks at last: with it, a vehicle's state is a
// reason of its own (0x3A); without it there is none.
constexpr int kNeverKnockedOff = 1, kLeavesWreck = 3;
void stay_seated(EntityRef ped) {
    PED::SET_PED_CAN_BE_KNOCKED_OFF_VEHICLE({ped.first, ped.second}, kNeverKnockedOff);
    PED::SET_PED_CONFIG_FLAG({ped.first, ped.second}, kLeavesWreck, FALSE);
}
bool getting_out(EntityRef ped, EntityRef vehicle) {
    return AITRANSPORT::IS_PED_EXITING_TRANSPORT({ped.first, ped.second}, {vehicle.first, vehicle.second}) != FALSE;
}
// Read in the exe (1.0.2.1): _GET_PED_SWEAT (game+0x4BCD940) returns the float at +0x374 of the ped's wetness data, the
// one SET_PED_SWEAT (game+0x4BDA790) writes.
float sweat(EntityRef ped) { return PED::_0x3EBFABE9D5A7677E(Ped{ped.first, ped.second}); }
void set_sweat(EntityRef ped, float amount) { PED::SET_PED_SWEAT(Ped{ped.first, ped.second}, amount); }

// Read in the exe (1.0.2.1): both look up the same part of the ped (game+0x50DBE50, by its id) and answer 0 without it;
// _GET_PED_STAMINA (game+0x4BCD8D0) returns its float at +0x58, _GET_PED_MAX_STAMINA (game+0x4BCD340) the one at +0x50.
// _RESTORE_PED_STAMINA (game+0x4BD54C0) adds that many times the most, so 1 fills it.
float stamina(EntityRef ped) { return PED::_GET_PED_STAMINA(Ped{ped.first, ped.second}); }
float most_stamina(EntityRef ped) { return PED::_GET_PED_MAX_STAMINA(Ped{ped.first, ped.second}); }
// MotionState_Run and MotionState_Sprint (joaat of V's names). Read in the exe (1.0.2.1): FORCE_PED_MOTION_STATE
// (game+0x4BEC560) asks game+0x3C93080 whether a ped may have a state; only the crouched and the fighting ones have a condition.
void set_running(EntityRef ped, bool sprint) {
    PED::FORCE_PED_MOTION_STATE({ped.first, ped.second}, sprint ? 0xBD8817DBu : 0xFFF7E7A4u, FALSE, 0, FALSE);
}
void rest(EntityRef ped) { PED::_RESTORE_PED_STAMINA(Ped{ped.first, ped.second}, 1.0f); }

} // namespace vimp::gamehost::ped
