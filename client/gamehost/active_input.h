// The active game input provider is selected at build time.
#pragma once
#include "host_input.h"

namespace vimp::gamehost::input {
using Active = GameInput<HostInput>;
}
