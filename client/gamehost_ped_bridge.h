#pragma once

#include "host/types.h"  // Ped, Vehicle, Vector3
#include "gamehost/ped.h"

// Keep SDK conversion outside callers' SEH frames. These wrappers do not
// validate inputs or install new fault handling; callers retain their policy.
namespace pedread {
using State = ::vimp::gamehost::ped::State;
inline std::int32_t read(Ped p, State state) {
    return ::vimp::gamehost::ped::read({p.a, p.b}, state);
}
inline std::int32_t in_vehicle(Ped p, Vehicle v) {
    return ::vimp::gamehost::ped::in_vehicle({p.a, p.b}, {v.a, v.b});
}
inline void stay_seated(Ped p) { ::vimp::gamehost::ped::stay_seated({p.a, p.b}); }
inline bool getting_out(Ped p, Vehicle v) { return ::vimp::gamehost::ped::getting_out({p.a, p.b}, {v.a, v.b}); }
inline Ped local_ped() {
    const auto p = ::vimp::gamehost::ped::local_ped();
    return {p.first, p.second};
}
} // namespace pedread
