#include "runtime.h"
#include "../host/host.h"

namespace vimp::gamehost {
namespace {
constexpr RuntimeInfo kRuntime{&host::gameBuild};
} // namespace

const RuntimeInfo& runtime_info() noexcept {
    return kRuntime;
}

} // namespace vimp::gamehost
