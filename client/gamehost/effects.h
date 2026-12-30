#pragma once

#include "natives.h"

namespace vimp::gamehost {

// A particle effect as the game's start functions take it: at a place, or on an entity (at: the offset), on one of its
// bones when bone is 0 or more. turn in radians. The asset must be loaded; lifetime checks and exception boundaries
// belong to the caller.
struct EffectStart {
    std::uint32_t asset = 0, name = 0;
    bool attached = false;
    EntityRef on{};
    std::int32_t bone = -1;
    float at[3] = {}, turn[3] = {}, scale = 1;
    bool flip[3] = {};
};
void request_effect_asset(std::uint32_t asset);
bool effect_asset_loaded(std::uint32_t asset);
std::int32_t start_looped_effect(const EffectStart& e);  // its handle
void start_effect(const EffectStart& e);                 // it plays once
bool effect_alive(std::int32_t handle);
void stop_effect(std::int32_t handle);  // no new particles; the ones in the air fade

}  // namespace vimp::gamehost
