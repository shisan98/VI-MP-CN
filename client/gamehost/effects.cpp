#include "effects.h"
#include "../host/natives.h"

// The six start functions have no name in natives.h. Read in the exe (build 1.0.2.1): name, [entity, [bone]], place or
// offset, turn (radians: it goes to the sine as it is), scale, three axes, a flag the game drops (never read), and a last
// number the game's own scripts leave 0. Each uses the asset USE_PARTICLE_FX_ASSET named just before, and forgets it.
namespace vimp::gamehost {
namespace {
Entity sdk_entity(EntityRef ref) { return {ref.first, ref.second}; }
Vector3 vec(const float v[3]) {
    Vector3 out{};
    out.x = v[0], out.y = v[1], out.z = v[2];
    return out;
}
}

void request_effect_asset(std::uint32_t asset) { STREAMING::REQUEST_NAMED_PTFX_ASSET(asset); }
bool effect_asset_loaded(std::uint32_t asset) { return STREAMING::HAS_NAMED_PTFX_ASSET_LOADED(asset) != 0; }

std::int32_t start_looped_effect(const EffectStart& e) {
    const int name = static_cast<int>(e.name);
    const Vector3 at = vec(e.at), turn = vec(e.turn);
    const Entity on = sdk_entity(e.on);
    GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(e.asset));
    if (!e.attached) return _UNNAMED::_0x98DF1D7AC33CD18C(name, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
    if (e.bone < 0) return _UNNAMED::_0x5841BD5608DDAE5F(name, on, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
    return _UNNAMED::_0x4F8D9BFB6F7973B3(name, on, e.bone, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
}
void start_effect(const EffectStart& e) {
    const int name = static_cast<int>(e.name);
    const Vector3 at = vec(e.at), turn = vec(e.turn);
    const Entity on = sdk_entity(e.on);
    GRAPHICS::USE_PARTICLE_FX_ASSET(static_cast<int>(e.asset));
    if (!e.attached) _UNNAMED::_0xAEF262DAD70A4BA1(name, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
    else if (e.bone < 0) _UNNAMED::_0xECCBF9DEA3198DF7(name, on, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
    else _UNNAMED::_0x57CE79C1E5D77DA6(name, on, e.bone, at, turn, e.scale, e.flip[0], e.flip[1], e.flip[2], FALSE, 0);
}
bool effect_alive(std::int32_t handle) { return GRAPHICS::DOES_PARTICLE_FX_LOOPED_EXIST(handle) != 0; }
void stop_effect(std::int32_t handle) { GRAPHICS::STOP_PARTICLE_FX_LOOPED(handle, FALSE); }

}  // namespace vimp::gamehost
