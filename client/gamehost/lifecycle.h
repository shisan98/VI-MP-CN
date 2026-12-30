// Built-in client scripts, registered on the currently linked game host.
#pragma once

#include "contract.h"
#include <cstdint>

namespace vimp::gamehost {

// Valid from module attach through detach. It is immutable and can be obtained
// without heap allocation, a lock, or lazy initialization under the loader lock.
const ScriptLifecycle& script_lifecycle() noexcept;

// Only from the currently executing game script fiber. Zero yields until the
// next frame; nonzero waits at least this many milliseconds. A scheduler backend
// must implement this operation; a silent no-op would spin the tick loop.
void yield_script(std::uint32_t milliseconds) noexcept;

}  // namespace vimp::gamehost
