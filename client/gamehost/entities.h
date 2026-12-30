#pragma once

#include "natives.h"

namespace vimp::gamehost {

// Observations run immediately on the game script thread. Submit the reference
// exactly as supplied (even the empty reference); lifetime checks and exception
// boundaries belong to the caller. No cache, snapshot, or implicit existence read.
struct EntityCoordinates { float x, y, z, w; };
std::int32_t entity_exists(EntityRef ref);
EntityCoordinates entity_coordinates(EntityRef ref, std::int32_t alive);
float entity_heading(EntityRef ref);
float entity_speed(EntityRef ref);

// One entity held by another, with the arguments a script gives ATTACH_ENTITY_TO_ENTITY.
struct AttachPlace {
    float offset[3], rotation[3];
    std::int32_t bone;
    std::uint8_t bits;  // the four booleans, the first in bit 0
    std::int32_t order;
};
std::int32_t entity_attached_to(EntityRef ref, EntityRef holder);
void attach_entity(EntityRef ref, EntityRef holder, const AttachPlace& place);
void detach_entity(EntityRef ref);

} // namespace vimp::gamehost
