#pragma once

#include <cstdint>

namespace vimp::gamehost {

// The engine's opaque 16-byte entity identity, not a script handle or a network ID.
// Do not serialize it or retain it across sessions.
struct EntityRef {
    std::uint64_t first;
    std::uint64_t second;
};

// Typed, in-process reads for VI:MP client code. Run synchronously on the game
// script thread. No native invoker or untyped pointer is exposed to resources.
struct GameNatives {
    using ReadModel = std::uint64_t (*)(EntityRef);
    ReadModel read_model = nullptr;

    // Same sentinel as GetEntityModel: zero for an empty ref/unavailable model.
    // Zero in just one half is valid. A successful result is the *full* key.
    std::uint64_t entity_model(EntityRef entity) const {
        return read_model && (entity.first || entity.second) ? read_model(entity) : 0;
    }
};

// Lookup only: tests whether the running game knows a declared native ID;
// does not invoke it, grant permission, cache, or change any caller policy.
struct NativeId { std::uint64_t value; };
bool has_native(NativeId id);

// Linked backend for this client build. Returns a small table by value.
GameNatives game_natives();

} // namespace vimp::gamehost
