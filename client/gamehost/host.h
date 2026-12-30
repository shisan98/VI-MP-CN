// Describes the first-party adapter selected at build time. This is not a
// runtime probe of the installed runner, operating system or NUI compositor.
#pragma once

#include "contract.h"

namespace vimp::gamehost {

[[nodiscard]] const HostInfo& host_info() noexcept;

} // namespace vimp::gamehost
