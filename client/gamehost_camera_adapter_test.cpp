// Link the real GameHost camera binding against the pinned SDK and record its calls.
// No game or display is opened. These are the two IDs in the pinned SDK's CAM wrappers.
#include "gamehost/camera.h"
#include "host/host.h"

#include <array>
#include <cstdio>
#include <vector>

namespace {
constexpr std::uint64_t fade = 0x0430B50DC8065BD9ull;
constexpr std::uint64_t render = 0x1B6BD1B0CCD7EE98ull;
std::vector<std::uint64_t> ids, args;
std::array<std::uint64_t, 16> result{};
unsigned calls = 0;
}

void vimp::host::beginNative(std::uint64_t id) { ids.push_back(id); args.clear(); }
void vimp::host::pushCell(std::uint64_t cell) { args.push_back(cell); }
std::uint64_t* vimp::host::runNative() { ++calls; return result.data(); }

int main() {
    using vimp::gamehost::GameCamera;
    int failures = 0;
    auto expect = [&](bool yes, const char* why) {
        if (!yes) { std::fprintf(stderr, "FAIL: %s\n", why); ++failures; }
    };
    expect(!GameCamera::is_screen_faded_in(), "zero SDK fade result is false");
    result[0] = 0xfffffff9; // SDK BOOL may use any nonzero value
    expect(GameCamera::is_screen_faded_in(), "nonzero SDK fade result is true");
    expect(args.empty() && ids == std::vector<std::uint64_t>{fade,fade} && calls == 2,
           "fresh non-mutating fade queries");
    GameCamera::render_script_cameras_now(true);
    expect(args == std::vector<std::uint64_t>{1,0,0,1,0,0}, "immediate enable preserves six arguments");
    GameCamera::render_script_cameras_now(false);
    expect(args == std::vector<std::uint64_t>{0,0,0,1,0,0}, "immediate disable preserves six arguments");
    GameCamera::render_script_cameras_now(false);
    expect(ids == std::vector<std::uint64_t>{fade,fade,render,render,render} && calls == 5,
           "no hidden per-frame reassertion, caching, construction or teardown");
    return failures ? 1 : 0;
}
