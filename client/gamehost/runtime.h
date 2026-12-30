#pragma once

#include <cstdint>

namespace vimp::gamehost {

// The game build stamp is a runtime value, not VI:MP's API version or capability
// bits. Never cache it and never substitute a known/supported game build.
struct RuntimeInfo {
    using Query = std::uint32_t (*)();
    Query read_game_build_stamp = nullptr;

    [[nodiscard]] std::uint32_t game_build_stamp() const {
        return read_game_build_stamp ? read_game_build_stamp() : 0;
    }
};

// Immutable service provided by the linked client backend.
[[nodiscard]] const RuntimeInfo& runtime_info() noexcept;

} // namespace vimp::gamehost
