#include "natives.h"
#include "../host/host.h"

namespace vimp::gamehost {

bool has_native(NativeId id) { return host::hasNative(id.value) != FALSE; }

GameNatives game_natives() {
    return {[](EntityRef entity) -> std::uint64_t {
        // GET_ENTITY_MODEL: the generated SDK wrapper returns a 32-bit Hash.
        // Use the documented cell interface to preserve VI:MP's 64-bit result.
        host::beginNative(0x6DEF2C9A2589560Cull);
        host::pushCell(entity.first);
        host::pushCell(entity.second);
        const auto* result = host::runNative();
        return result ? result[0] : 0;
    }};
}

} // namespace vimp::gamehost
