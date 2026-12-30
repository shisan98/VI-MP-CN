#pragma once

#include "natives.h"

namespace vimp::gamehost {

// Game-thread operations. Callers retain all authority, eligibility and timing checks.
float vehicle_engine_health(EntityRef vehicle);
float vehicle_body_health(EntityRef vehicle);
float vehicle_tank_health(EntityRef vehicle);
// Takes health, 0 to 1, from its engine and its petrol tank, down to 0. A part that loses none is left alone.
void hurt_vehicle(EntityRef vehicle, float engine, float tank);
void unlock_vehicle_doors(EntityRef vehicle);
// The litres its tank holds and the litres in it. Both stay as they are, or become 0, for one with no tank.
void vehicle_petrol(EntityRef vehicle, float& capacity, float& level);
// 0 (empty) to 1 (full).
void set_vehicle_petrol(EntityRef vehicle, float fraction);
// A helicopter's searchlight. False for a vehicle that has none.
bool vehicle_searchlight(EntityRef vehicle);
// Gives a vehicle that has none the game's record of vehicle weapons: only for one whose owner's has its light on, or
// to put out a light we lit.
void set_vehicle_searchlight(EntityRef vehicle, bool on);
// The mud on a vehicle, 0 to 1. Reads what it is drawn with, without checking it is there: call it guarded.
float vehicle_mud(EntityRef vehicle);
void set_vehicle_mud(EntityRef vehicle, float level);
// Keeps a vehicle in the game's full simulation, however far it is; false: as the game likes again.
void keep_vehicle_simulated(EntityRef vehicle, bool on);
// Whether a model, by its whole 64-bit key, is a plane or a helicopter.
bool vehicle_model_flies(std::uint64_t model);
bool vehicle_model_is_plane(std::uint64_t model);
// The vehicle a ped is in, 0 for none.
EntityRef vehicle_of_ped(EntityRef ped);
// The vehicle's own weapon a ped has in use (a plane's cannon, a car's machine gun), 0: none, or it leans out and fires
// what it holds.
std::uint32_t vehicle_weapon_in_use(EntityRef ped);
// A point as seen from a vehicle (x right, y ahead, z up), and back.
void seen_from_vehicle(EntityRef vehicle, const float world[3], float local[3]);
void from_vehicle_to_world(EntityRef vehicle, const float local[3], float world[3]);
// Which of these bones it has: bit i, bones[i] (joaat of the name).
std::uint32_t vehicle_bones(EntityRef vehicle, const std::uint32_t* bones, int count);
// Where one is. False: it does not have it.
bool vehicle_bone_at(EntityRef vehicle, std::uint32_t bone, float world[3]);
// How far away the game still draws it, in metres.
void set_vehicle_draw_distance(EntityRef vehicle, int metres);
// Turns a vehicle's radio on at a station, by its place in the game's list (GET_PLAYER_RADIO_STATION_INDEX). False: no such
// station, or it has no radio. A player who tunes it later has the last word.
bool play_vehicle_radio(EntityRef vehicle, int station);
// ... and leaves it as the game has it again.
void release_vehicle_radio(EntityRef vehicle);
// Whether the radio of the car we are in plays. The game goes on naming its station while it is off.
bool player_radio_on();
// Which of these bones' parts have come off it: bit i, bones[i] (joaat of the name). A part it never had has not.
uint16_t vehicle_parts_off(EntityRef vehicle, const uint32_t* bones, int count);
// Takes one off. vanish: gone at once, else it falls. False: it has no such part, or it is off already.
bool break_vehicle_part(EntityRef vehicle, uint32_t bone, bool vanish);
// No glass of it is broken. A window rolled down or taken out whole is not broken; IS_VEHICLE_WINDOW_INTACT says no for them.
bool vehicle_glass_whole(EntityRef vehicle);
// One window down or up, by the game's own rolling. Nothing happens to one that is broken or that it does not have.
void roll_vehicle_window(EntityRef vehicle, int window, bool down);
// Apply only for the current frame, in the game's normal/random/parked order.
void set_vehicle_density_this_frame(float normal, float random, float parked);

} // namespace vimp::gamehost
