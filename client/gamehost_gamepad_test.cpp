// No game or controller required: test the conversion used by the host
// adapter, and the same focus-gated GameInput entry point as the Lua client.
#include "gamehost/host_gamepad.h"
#include <cstdio>
#include <cstdlib>

namespace {
using namespace vimp::gamehost::input;

// On Windows also instantiate the conversion with the exact SDK type.
#ifdef _WIN32
} // namespace
#include "host/host.h"
namespace {
using Raw = vimp::host::PadState;
#else
struct Raw {
    std::uint16_t buttons;
    std::uint8_t leftTrigger, rightTrigger;
    std::int16_t thumbLX, thumbLY, thumbRX, thumbRY;
};
#endif
using Reader = int (*)(Raw*);
struct Fixture {
    static inline Reader read{};
    static inline unsigned calls{}, samples{};
    static inline bool present{};
    static inline Raw raw{};
    static int perform(Raw* out) {
        ++samples;
        *out = raw;
        return present;
    }
    static bool gamepadSupported() { return read != nullptr; }
    static std::optional<GamepadState> readGamepad() {
        ++calls;
        return detail::samplePad<Raw>(read);
    }
};
using Input = GameInput<Fixture>;
void require(bool ok, const char* why) {
    if (!ok) { std::fprintf(stderr, "%s\n", why); std::exit(1); }
}
} // namespace

int main() {
    require(!Input::gamepadSupported(), "old host has no optional reader");
    require(!Input::readGamepad(true) && !Fixture::samples, "missing export is unavailable");
    Fixture::read = Fixture::perform;
    require(Input::gamepadSupported() && !Fixture::samples, "capability probe is not a hardware poll");
    require(!Input::readGamepad(true) && Fixture::samples == 1, "unplugged pad is unavailable");
    Fixture::present = true;
    const auto idle = Input::readGamepad(true);
    require(idle && !idle->buttons && !idle->leftTrigger && !idle->thumbLX, "connected idle pad is not nil");
    const auto before = Fixture::calls;
    require(!Input::readGamepad(false) && Fixture::calls == before && Fixture::samples == 2,
            "background cannot read a controller");
    Fixture::raw = {0xC005u, 0, 255, -32768, 32767, -12345, 12345};
    const auto active = Input::readGamepad(true);
    require(active && active->buttons == 0xC005u && active->leftTrigger == 0 && active->rightTrigger == 255 &&
            active->thumbLX == -32768 && active->thumbLY == 32767 && active->thumbRX == -12345 &&
            active->thumbRY == 12345 && Fixture::samples == 3, "full merged-controller sample preserved");
    Fixture::present = false;
    require(!Input::readGamepad(true), "disconnect never leaks stale buttons");
    std::puts("GameHost gamepad: all checks passed");
}
