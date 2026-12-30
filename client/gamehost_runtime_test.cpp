// Runtime metadata is queried each time and never promotes unknown builds.
#include "gamehost/runtime.h"

#include <cstdio>
#include <initializer_list>

namespace {

unsigned build_calls;
std::uint32_t next_build;
std::uint32_t read_build() { ++build_calls; return next_build; }

bool run() {
    using vimp::gamehost::RuntimeInfo;
    const RuntimeInfo absent{};
    if (absent.game_build_stamp()) return false;
    const RuntimeInfo mock{&read_build};
    unsigned calls = 0;
    for (const std::uint32_t build : {1794606036u, 0u, 0xffffffffu}) {
        next_build = build;
        if (mock.game_build_stamp() != build || build_calls != ++calls) return false;
    }
    return true;
}

} // namespace

int main() {
    if (!run()) {
        std::fputs("GameHost runtime metadata did not preserve provider values or query counts\n", stderr);
        return 1;
    }
    return 0;
}
