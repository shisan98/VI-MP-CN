#pragma once

#include "natives.h"

namespace vimp::gamehost {

// First-party script-fiber service. Exactly one call to the backend; creation
// may yield. The caller retains responsibility for cancellation, network
// ownership, validation, and teardown, exactly as it does for the legacy SDK.
enum class SpawnKind { object, ped, vehicle };
struct SpawnPosition { float x, y, z, w; };
struct SpawnRequest {
    SpawnKind kind;
    std::uint64_t model;
    SpawnPosition position;
    float heading; // radians, ignored for objects
};
struct SpawnResult {
    std::int32_t status;
    EntityRef entity;
};

// Preserve initial output and return what the backend wrote even on failure.
// A nonzero status does not by itself guarantee a valid/live entity.
SpawnResult spawn_entity(const SpawnRequest& request, EntityRef initial = {});

} // namespace vimp::gamehost
