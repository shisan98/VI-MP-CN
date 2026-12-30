// rawkeys.h without the game: frames of key states in, what the IsRawKey* functions answer out.
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

#include "rawkeys.h"

namespace {
int g_fail = 0;
#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);        \
            ++g_fail;                                               \
        }                                                           \
    } while (0)

bool g_held[rawkeys::kKeys] = {};
bool held(int vk) { return g_held[vk]; }

using rawkeys::Ask;
bool is(const rawkeys::State& s, int vk, Ask a) { return rawkeys::ask(s, vk, a, false); }
}  // namespace

int main() {
    constexpr int E = 0x45, F = 0x46;
    rawkeys::State s;
    // Nothing is read before a script asks.
    g_held[E] = true;
    rawkeys::frame(s, true, held);
    CHECK(!s.used && !s.now[E]);
    // The first ask: E, held while nobody looked, stays up until let go; nothing is just pressed.
    rawkeys::start(s, true, held);
    CHECK(is(s, E, Ask::Up) && !is(s, E, Ask::Pressed));
    g_held[E] = false;
    rawkeys::frame(s, true, held);
    CHECK(is(s, E, Ask::Up) && !is(s, E, Ask::Released));
    // Pressed: one frame; down while held; released: one frame.
    g_held[E] = true;
    rawkeys::frame(s, true, held);
    CHECK(is(s, E, Ask::Pressed) && is(s, E, Ask::Down) && !is(s, E, Ask::Up));
    rawkeys::frame(s, true, held);
    CHECK(!is(s, E, Ask::Pressed) && is(s, E, Ask::Down));
    g_held[E] = false;
    rawkeys::frame(s, true, held);
    CHECK(is(s, E, Ask::Released) && is(s, E, Ask::Up) && !is(s, E, Ask::Down));
    rawkeys::frame(s, true, held);
    CHECK(!is(s, E, Ask::Released) && is(s, E, Ask::Up));
    // DisableRawKeyThisFrame: says it is down, hides it from IsRawKey* this frame only; IsDisabledRawKey* see it.
    g_held[F] = true;
    rawkeys::frame(s, true, held);
    CHECK(rawkeys::disable(s, F));
    CHECK(!is(s, F, Ask::Down) && !is(s, F, Ask::Pressed) && is(s, F, Ask::Up));
    CHECK(rawkeys::ask(s, F, Ask::Down, true) && rawkeys::ask(s, F, Ask::Pressed, true));
    rawkeys::frame(s, true, held);
    CHECK(is(s, F, Ask::Down));
    // The game loses the keyboard: up, released once; F still held when it comes back stays up until let go.
    rawkeys::frame(s, false, held);
    CHECK(is(s, F, Ask::Released) && is(s, F, Ask::Up));
    rawkeys::frame(s, true, held);
    CHECK(is(s, F, Ask::Up) && !is(s, F, Ask::Pressed));
    g_held[F] = false;
    rawkeys::frame(s, true, held);
    g_held[F] = true;
    rawkeys::frame(s, true, held);
    CHECK(is(s, F, Ask::Pressed));
    // Keys out of range answer false to everything.
    for (int64_t vk : {int64_t{0}, int64_t{-1}, int64_t{256}, int64_t{1} << 40}) {
        CHECK(!rawkeys::ask(s, vk, Ask::Down, false) && !rawkeys::ask(s, vk, Ask::Up, false) && !rawkeys::disable(s, vk));
    }
    if (g_fail) return 1;
    std::printf("rawkeys test passed\n");
    return 0;
}
