// First-party VI:MP host contract. Source-level C++17 API used inside one
// client binary, NOT an ABI for independently compiled/loadable plug-ins.
#pragma once

#include <cstdint>

namespace vimp::gamehost {

inline constexpr std::uint16_t kApiMajor = 1;
inline constexpr std::uint16_t kApiMinor = 2;
using Capabilities = std::uint64_t;

// Stable single-bit identifiers. A capability describes the specific service
// exposed by VI:MP, not an entire SDK, native catalogue, or operating system.
enum class Capability : Capabilities {
    script_lifecycle = 1ull << 0,
    keyboard_events  = 1ull << 1,
    input_blocking   = 1ull << 2,
    overlay_drawing  = 1ull << 3, // immediate 2D primitives, not HTML/NUI
    entity_model        = 1ull << 4, // typed entity-model read only
    runtime_info        = 1ull << 5, // build stamp and backend version
    gamepad_query       = 1ull << 6, // optional runtime service, not device presence
    entity_spawning     = 1ull << 7, // existing game-thread spawn operations
    native_availability = 1ull << 8, // availability query, not invocation
    entity_observation  = 1ull << 9, // migrated existence, coordinate, heading, speed reads
    vehicle_services    = 1ull << 10, // health, lock and density operations
    ped_observation     = 1ull << 11, // selected player/ped states
    camera_presentation = 1ull << 12, // fade query and immediate script camera toggle
};

[[nodiscard]] constexpr Capabilities capability_bit(Capability capability) noexcept {
    return static_cast<Capabilities>(capability);
}

struct HostInfo {
    std::uint16_t api_major{};
    std::uint16_t api_minor{};
    Capabilities capabilities{};
    const char* backend_name{}; // borrowed static diagnostic label, never an authorization decision
};

// Providers on the same major must retain the behavior of lower minor levels.
[[nodiscard]] constexpr bool compatible(const HostInfo& host,
                                        std::uint16_t required_major = kApiMajor,
                                        std::uint16_t minimum_minor = kApiMinor) noexcept {
    return host.api_major == required_major && host.api_minor >= minimum_minor;
}

[[nodiscard]] constexpr bool supports(const HostInfo& host, Capability capability) noexcept {
    const auto bit = capability_bit(capability);
    return compatible(host) && bit != 0 && (bit & (bit - 1)) == 0 &&
           (host.capabilities & bit) != 0;
}

using ScriptEntry = void (*)();

// Module is the caller's own first-party module identity. No ownership
// transfer. Callbacks must remain valid until that module unregisters.
// Mirrors the existing host lifecycle: registration is per callback,
// unregistration is per module, not per callback.
struct ScriptLifecycle {
    void (*register_script)(void* module, ScriptEntry entry){};
    void (*unregister_scripts)(void* module){};
};

[[nodiscard]] constexpr bool available(const ScriptLifecycle& service) noexcept {
    return service.register_script && service.unregister_scripts;
}

// True means the request was forwarded exactly once. The underlying service
// returns void; this is not proof of execution, registration success, or an
// idempotence promise. A missing pair or invalid argument has no effect.
inline bool register_script(const ScriptLifecycle& service, void* module, ScriptEntry entry) {
    if (!available(service) || !module || !entry) return false;
    service.register_script(module, entry);
    return true;
}

inline bool unregister_scripts(const ScriptLifecycle& service, void* module) {
    if (!available(service) || !module) return false;
    service.unregister_scripts(module);
    return true;
}

} // namespace vimp::gamehost
