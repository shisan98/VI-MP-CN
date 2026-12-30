#pragma once

#include <cstdint>

#include "natives.h"

namespace vimp::gamehost {

// The doors of buildings and gates. The game names one by 64 bits made from its place on the map (game+0x3CE29F0).
// The caller guards these: they run the game's own code.
std::uint64_t door_of(EntityRef object);       // 0: not a door
bool door_here(std::uint64_t door);            // its object is in the world now
bool door_locked(std::uint64_t door);
float door_ratio(std::uint64_t door);          // -1 to 1, 0 shut; 0 for one the game does not have
void door_move(std::uint64_t door, float ratio);  // swings there; the game refuses it on a locked one

} // namespace vimp::gamehost
