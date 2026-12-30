#include "vehicle.h"
#include <cstring>
#include "../host/natives.h"

namespace vimp::gamehost {

float vehicle_engine_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_ENGINE_HEALTH(Vehicle{v.first, v.second});
}

float vehicle_body_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_BODY_HEALTH(Vehicle{v.first, v.second});
}

// GET_VEHICLE_PETROL_TANK_HEALTH (game+0x4A87020) and SET_VEHICLE_PETROL_TANK_HEALTH (game+0x4A94170).
float vehicle_tank_health(EntityRef v) {
    return VEHICLE::GET_VEHICLE_PETROL_TANK_HEALTH(Vehicle{v.first, v.second});
}

void hurt_vehicle(EntityRef v, float engine, float tank) {
    const Vehicle vehicle{v.first, v.second};
    if (engine > 0.f) {
        const float left = vehicle_engine_health(v) - engine;
        VEHICLE::SET_VEHICLE_ENGINE_HEALTH(vehicle, left > 0.f ? left : 0.f);
    }
    if (tank > 0.f) {
        const float left = vehicle_tank_health(v) - tank;
        VEHICLE::SET_VEHICLE_PETROL_TANK_HEALTH(vehicle, left > 0.f ? left : 0.f);
    }
}

void unlock_vehicle_doors(EntityRef v) {
    VEHICLE::SET_VEHICLE_DOORS_LOCKED(Vehicle{v.first, v.second}, 1);
}

// GET_VEHICLE_PETROL_CAPACITY_AND_LEVEL and SET_PETROL_LEVEL_FRACTION: not in the name table.
void vehicle_petrol(EntityRef v, float& capacity, float& level) {
    gta::invoke<void>(0x9D3825FF88C2ACF0ull, Vehicle{v.first, v.second}, &capacity, &level);
}

void set_vehicle_petrol(EntityRef v, float fraction) {
    gta::invoke<void>(0x27AF2B2CB362AC7Bull, Vehicle{v.first, v.second}, fraction);
}

// IS_VEHICLE_SEARCHLIGHT_ON (game+0x4AA6F20) and SET_VEHICLE_SEARCHLIGHT (vehicle, on, two flags kept at +0xE5 and +0xE6
// of the light; game+0x4A9C690): both go by the light's variable 0xC933E605.
bool vehicle_searchlight(EntityRef v) {
    return VEHICLE::_0x75184D8663916D1F(Vehicle{v.first, v.second}) != FALSE;
}

void set_vehicle_searchlight(EntityRef v, bool on) {
    VEHICLE::_0x656F4E4D7BF52DB0(Vehicle{v.first, v.second}, on ? TRUE : FALSE, FALSE, FALSE);
}

// _SET_VEHICLE_MUD_LEVEL (vehicle, 0..1; game+0x4AA1020) writes +0xBC of what the vehicle is drawn with, next to its dirt
// (+0xA4), and ignores anything outside; 0x0A701377E82B5CF3 (vehicle; game+0x4AAEEA0) returns that same field.
float vehicle_mud(EntityRef v) {
    return _UNNAMED::_0x0A701377E82B5CF3(Vehicle{v.first, v.second});
}

void set_vehicle_mud(EntityRef v, float level) {
    VEHICLE::_SET_VEHICLE_MUD_LEVEL(Vehicle{v.first, v.second}, level);
}

// 0xE92DAF88603C3425 (vehicle, on; game+0x4A8EEF0), next to SET_DISABLE_SUPERDUMMY and like it: that one sets 4 in the flags
// (+0x10) of the vehicle's simulation, which rules out the simplest form only, and this one 0x400, for which the game picks
// the full one (game+0x2E5593) as long as the ground there is loaded.
void keep_vehicle_simulated(EntityRef v, bool on) {
    _UNNAMED::_0xE92DAF88603C3425(Vehicle{v.first, v.second}, on ? TRUE : FALSE);
}

// Each compares the type in the model's info (+0x1DC, which a vehicle keeps at +0xFA): 1 for a plane (game+0x213BCE0), 5 for a helicopter (game+0x213BD70). Lists of names have the last
// one, 0x6241EB3F464A92E9, as IS_THIS_MODEL_A_CAR; the rotor natives (game+0x5A52A20) take types 5 and 6 only.
bool vehicle_model_flies(std::uint64_t model) {
    return VEHICLE::_0x535078529427C5E3(model) != FALSE || VEHICLE::_0x6241EB3F464A92E9(model) != FALSE;
}

bool vehicle_model_is_plane(std::uint64_t model) { return VEHICLE::_0x535078529427C5E3(model) != FALSE; }

EntityRef vehicle_of_ped(EntityRef ped) {
    const Entity v = PED::GET_VEHICLE_PED_IS_USING(Ped{ped.first, ped.second}, FALSE);
    return {v.a, v.b};
}

// GET_CURRENT_PED_VEHICLE_WEAPON (ped, out; game+0x4A827E0): writes the u32 name of the vehicle weapon the ped's weapon
// manager has in use (its +0x14C0), and says no when there is none.
std::uint32_t vehicle_weapon_in_use(EntityRef ped) {
    const Ped who{ped.first, ped.second};
    alignas(16) std::uint64_t out[2] = {};
    if (!WEAPON::GET_CURRENT_PED_VEHICLE_WEAPON(who, reinterpret_cast<Any>(out))) return 0;
    const std::uint32_t weapon = static_cast<std::uint32_t>(out[0]);
    if (!weapon || !WEAPON::IS_WEAPON_VALID(weapon) || PED::IS_PED_DOING_DRIVEBY(who)) return 0;
    return weapon;
}

namespace {
Vector3 vec3(const float v[3]) {
    Vector3 r{};
    r.x = v[0], r.y = v[1], r.z = v[2];
    return r;
}
}  // namespace

void seen_from_vehicle(EntityRef v, const float world[3], float local[3]) {
    const Vector3 o = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(Vehicle{v.first, v.second}, vec3(world));
    local[0] = o.x, local[1] = o.y, local[2] = o.z;
}

void from_vehicle_to_world(EntityRef v, const float local[3], float world[3]) {
    const Vector3 w = ENTITY::GET_OFFSET_FROM_ENTITY_IN_WORLD_COORDS(Vehicle{v.first, v.second}, vec3(local));
    world[0] = w.x, world[1] = w.y, world[2] = w.z;
}

std::uint32_t vehicle_bones(EntityRef v, const std::uint32_t* bones, int count) {
    const Vehicle car{v.first, v.second};
    std::uint32_t has = 0;
    for (int i = 0; i < count && i < 32; ++i)
        if (ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bones[i])) > 0) has |= 1u << i;
    return has;
}

bool vehicle_bone_at(EntityRef v, std::uint32_t bone, float world[3]) {
    const Vehicle car{v.first, v.second};
    const int at = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bone));
    if (at <= 0) return false;
    const Vector3 w = ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(car, at);
    world[0] = w.x, world[1] = w.y, world[2] = w.z;
    return true;
}

void set_vehicle_draw_distance(EntityRef v, int metres) {
    ENTITY::SET_ENTITY_LOD_DIST(Vehicle{v.first, v.second}, metres);
}

// Read in the exe (1.0.2.1). GET_RADIO_STATION_NAME (game+0x4BF4A40) gives the hash of the station at a place of the list,
// one fixed hash past its end. 0x334FA1E99A0A0520 (entity, settings; game+0x4BF73E0) reads the settings after 8 bytes: u32
// who sets it (8: a script), u32 the station, three hashes (a list of stations, a genre, an object; 0: none), i32 1 on or 2
// off, i32 0, two i32 below 0 when not used, six flags (the first, fourth and fifth on as the game's own default), and puts
// them over what the vehicle's radio had. It copies them. 0x4ED9D3B85094E07B (game+0x4BF7E10) takes a script's on or off
// away. When a player tunes the radio the game drops everything put over it (game+0x36A7770).
bool play_vehicle_radio(EntityRef v, int station) {
    constexpr int kPastTheEnd = 254;
    if (station < 0 || station >= kPastTheEnd) return false;
    const int hash = AUDIO::GET_RADIO_STATION_NAME(station);
    if (!hash || hash == AUDIO::GET_RADIO_STATION_NAME(kPastTheEnd)) return false;
    alignas(16) static unsigned char block[64];
    std::memset(block, 0, sizeof block);
    const int settings[9] = {8, hash, 0, 0, 0, 1, 0, -1, -1};
    std::memcpy(block + 8, settings, sizeof settings);
    block[8 + 0x24] = block[8 + 0x27] = block[8 + 0x28] = 1;
    const Vehicle car{v.first, v.second};
    return AUDIO::_0x334FA1E99A0A0520(car, reinterpret_cast<Any>(block)) != FALSE;
}

// Seen in the game (2026-12-26): true while the radio wheel shows the song, false while it says the radio is off.
bool player_radio_on() { return AUDIO::_0x621221D12B11A7C3() != FALSE; }

void release_vehicle_radio(EntityRef v) { _UNNAMED::_0x4ED9D3B85094E07B(Vehicle{v.first, v.second}); }

// Read in the exe (1.0.2.1). 0xD336C4798690C1D2 (entity, bone index; game+0x3C0EBB0): that bone's piece of the vehicle is off;
// false for a bone with no piece and for a vehicle with none broken yet. 0x6794003CE830F2E7 (entity, bone index, vanish;
// game+0x3C05E80) takes it off; only the piece's own bone does, and bone 0 means something else (every piece): never
// asked for. The game's scripts call it on vehicles, beside SET_VEHICLE_DOOR_BROKEN.
uint16_t vehicle_parts_off(EntityRef v, const uint32_t* bones, int count) {
    const Vehicle car{v.first, v.second};
    uint16_t off = 0;
    for (int i = 0; i < count && i < 16; ++i) {
        const int at = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bones[i]));
        if (at > 0 && _UNNAMED::_0xD336C4798690C1D2(car, at)) off = static_cast<uint16_t>(off | 1 << i);
    }
    return off;
}

bool break_vehicle_part(EntityRef v, uint32_t bone, bool vanish) {
    const Vehicle car{v.first, v.second};
    const int at = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(car, static_cast<int>(bone));
    if (at <= 0 || _UNNAMED::_0xD336C4798690C1D2(car, at)) return false;
    _UNNAMED::_0x6794003CE830F2E7(car, at, vanish ? TRUE : FALSE);
    return true;
}

// Read in the exe (1.0.2.1). 0x21198AC5880B28AC (vehicle; game+0x4ABD740): none of the bits that breaking a glass sets
// (game+0x1563CE0) is set. ROLL_DOWN_WINDOW and ROLL_UP_WINDOW (vehicle, window; game+0x5AAC780) set and clear the
// window's own byte at +0x4C0, the one that IS_VEHICLE_WINDOW_INTACT (game+0x4EC0400) answers no for.
bool vehicle_glass_whole(EntityRef v) { return _UNNAMED::_0x21198AC5880B28AC(Vehicle{v.first, v.second}) != FALSE; }

void roll_vehicle_window(EntityRef v, int window, bool down) {
    if (down) VEHICLE::ROLL_DOWN_WINDOW(Vehicle{v.first, v.second}, window);
    else VEHICLE::ROLL_UP_WINDOW(Vehicle{v.first, v.second}, window);
}

void set_vehicle_density_this_frame(float normal, float random, float parked) {
    VEHICLE::SET_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(normal);
    VEHICLE::SET_RANDOM_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(random);
    VEHICLE::SET_PARKED_VEHICLE_DENSITY_MULTIPLIER_THIS_FRAME(parked);
}

} // namespace vimp::gamehost
