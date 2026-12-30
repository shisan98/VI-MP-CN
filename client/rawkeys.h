// FiveM's raw key functions (IsRawKeyDown, IsRawKeyPressed, IsRawKeyReleased, IsRawKeyUp, DisableRawKeyThisFrame and
// the IsDisabledRawKey* ones), without the game: the state of each virtual key, read once a frame by the script tick.
// A key counts only while the game has the keyboard, by the same rule as RegisterRawKeymap: one still held when the
// keyboard comes back stays up until it is let go. DisableRawKeyThisFrame hides a key from the IsRawKey* functions
// until the next frame; the IsDisabledRawKey* ones still see it. Nothing is read until a script asks once.
#pragma once

#include <cstdint>

#include "keyheld.h"

namespace rawkeys {

constexpr int kKeys = 256;

struct State {
    bool used = false;  // a script asked: read every frame from now on
    bool now[kKeys] = {}, before[kKeys] = {}, stale[kKeys] = {}, disabled[kKeys] = {};
};

enum class Ask { Down, Pressed, Released, Up };

inline bool valid(int64_t vk) { return vk > 0 && vk < kKeys; }

// Once a frame, before the scripts run. `held(vk)`: whether the key is down now (GetAsyncKeyState in the game).
template <class Held>
void frame(State& s, bool focused, Held held) {
    if (!s.used) return;
    for (int vk = 1; vk < kKeys; ++vk) {
        s.before[vk] = s.now[vk];
        s.now[vk] = keyheld::down(held(vk), focused, s.stale[vk]);
        s.disabled[vk] = false;
    }
}

// The first ask: what is held now counts as held before too, so nothing looks just pressed.
template <class Held>
void start(State& s, bool focused, Held held) {
    if (s.used) return;
    s.used = true;
    for (int vk = 1; vk < kKeys; ++vk) {
        s.stale[vk] = held(vk);  // held while nobody looked: up until let go, as a key held when focus comes back
        s.now[vk] = s.before[vk] = keyheld::down(held(vk), focused, s.stale[vk]);
    }
}

// `evenDisabled`: the IsDisabledRawKey* functions. An unknown key is never down (and never up either: FiveM's answer
// for an index out of range is false).
inline bool ask(const State& s, int64_t vk, Ask a, bool evenDisabled) {
    if (!valid(vk)) return false;
    const int k = static_cast<int>(vk);
    if (s.disabled[k] && !evenDisabled) return a == Ask::Up;
    switch (a) {
        case Ask::Down: return s.now[k];
        case Ask::Pressed: return s.now[k] && !s.before[k];
        case Ask::Released: return !s.now[k] && s.before[k];
        case Ask::Up: return !s.now[k];
    }
    return false;
}

// DisableRawKeyThisFrame: whether it is down, and hidden from the IsRawKey* functions until the next frame.
inline bool disable(State& s, int64_t vk) {
    if (!valid(vk)) return false;
    s.disabled[vk] = true;
    return s.now[vk];
}

}  // namespace rawkeys
