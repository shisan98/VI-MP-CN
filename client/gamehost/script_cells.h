#pragma once

#include <cstdint>
#include <cstring>

namespace vimp::gamehost::detail {

// Private transport for the client script marshaller, not part of the resource API.
// The caller has already checked the binding and owns all out slots and strings.
// One frame at a time on the current script fiber; never yield between begin and
// finish. The SDK owns the return cells until the next invocation on that fiber.
class ScriptCells {
public:
    explicit ScriptCells(std::uint64_t declared_id);
    ScriptCells(const ScriptCells&) = delete;
    ScriptCells& operator=(const ScriptCells&) = delete;
    void push(std::uint64_t cell);
    const std::uint64_t* finish();

    void push_float(float value) {
        static_assert(sizeof(float) == sizeof(std::uint32_t));
        std::uint32_t bits;
        std::memcpy(&bits, &value, sizeof(bits));
        push(bits);
    }

    void push_vec3(float x, float y, float z) {
        std::uint64_t xy = 0;
        std::memcpy(&xy, &x, sizeof(x));
        std::memcpy(reinterpret_cast<char*>(&xy) + sizeof(x), &y, sizeof(y));
        push(xy);
        push_float(z);
    }
};

} // namespace vimp::gamehost::detail
