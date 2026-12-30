// Conversion of the host's merged-controller sample. The raw type and the
// reader are supplied by the binding (host::PadState in production).
#pragma once

#include "input.h"

namespace vimp::gamehost::input::detail {
template<class RawPad, class Reader>
[[nodiscard]] std::optional<GamepadState> samplePad(Reader read) {
    RawPad raw{};
    if (!read || !read(&raw)) return std::nullopt;
    return GamepadState{raw.buttons, raw.leftTrigger, raw.rightTrigger,
                        raw.thumbLX, raw.thumbLY, raw.thumbRX, raw.thumbRY};
}
} // namespace vimp::gamehost::input::detail
