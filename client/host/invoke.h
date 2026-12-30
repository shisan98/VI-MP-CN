// Typed calls of the game's natives, for natives.h and the client: gta::invoke<R>(id, args...).
#pragma once
#include <cstring>
#include <type_traits>
#include "host.h"

namespace gta {

template <typename T>
inline void push(const T& v) {
    static_assert(sizeof(T) <= 16, "an argument is one or two cells");
    if constexpr (std::is_same_v<T, bool>) {
        vimp::host::pushCell(v ? 1 : 0);
    } else if constexpr (sizeof(T) <= 8) {
        uint64_t c = 0;
        std::memcpy(&c, &v, sizeof(T));
        vimp::host::pushCell(c);
    } else {
        uint64_t c[2] = {0, 0};
        std::memcpy(c, &v, sizeof(T));
        vimp::host::pushCell(c[0]);
        vimp::host::pushCell(c[1]);
    }
}

template <typename R, typename... A>
inline R invoke(uint64_t id, A... args) {
    vimp::host::beginNative(id);
    (push(args), ...);
    [[maybe_unused]] uint64_t* ret = vimp::host::runNative();
    if constexpr (!std::is_void_v<R>) {
        R out{};
        if constexpr (std::is_same_v<R, bool>) {
            out = (ret[0] & 0xFF) != 0;
        } else {
            std::memcpy(&out, ret, sizeof(R));
        }
        return out;
    }
}

}  // namespace gta
