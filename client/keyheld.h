#pragma once
#include <array>
#include <cstdint>

namespace keyheld {

inline bool steady(bool now, bool& was) {
    const bool r = now && was;
    was = now;
    return r;
}

inline bool down(bool held, bool focused, bool& stale) {
    if (!focused) stale = true;
    else if (!held) stale = false;
    return focused && held && !stale;
}

// Only movement keys already bound by a resource. The window delivers transitions
// between script ticks, including both halves of a short press. No event queue:
// keep the elapsed time of completed taps and an outstanding press per key.
inline constexpr int movementKeys[] = {'W', 'A', 'S', 'D', 'Q', 'E', 0x20, 0x11, 0x10, 0x12};
inline constexpr int movementCount = sizeof(movementKeys) / sizeof(*movementKeys);
inline int movementIndex(int vk) {
    for (int i = 0; i < movementCount; ++i)
        if (movementKeys[i] == vk) return i;
    return -1;
}

struct Motion {
    bool held = false;
    unsigned tapMs = 0;
};
using MotionFrame = std::array<Motion, movementCount>;

struct Movement {
    struct Key {
        uint32_t start = 0;
        bool pressed = false;
        unsigned ms = 0;
    };
    std::array<Key, movementCount> keys{};
    unsigned bindings = 0;
    uint32_t since = 0;

    void clear(uint32_t now) {
        keys = {};
        since = now;
    }

    void event(int vk, bool press, bool repeat, uint32_t time) {
        const int i = movementIndex(vk);
        if (i < 0 || !(bindings & (1u << i)) || repeat || time - since >= 0x80000000u) return;
        auto& k = keys[i];
        if (press && !k.pressed) {
            k.start = time;
            k.pressed = true;
        } else if (!press && k.pressed) {
            const uint32_t duration = time - k.start;
            // A long stall must not make a short adjustment teleport the camera.
            k.ms += duration == 0 ? 1u : duration > 100 ? 100u : duration;
            k.pressed = false;
        }
    }

    MotionFrame sample(unsigned mask, uint32_t now) {
        MotionFrame result{};
        for (int i = 0; i < movementCount; ++i) {
            const auto& k = keys[i];
            if (mask & (1u << i))
                result[i] = {k.pressed, k.ms > 100 ? 100u : k.ms};
        }
        // A release after a sampled press must never generate another tap.
        clear(now);
        bindings = mask;
        return result;
    }
};

inline Motion motion(Motion message, bool previous, bool mapped, bool physical) {
    // The host can still report all keys up for one frame after a page closes.
    // Only a new, non-repeating down in the game can start motion in that gap.
    const bool held = mapped || message.held || (physical && previous);
    return {held, held ? 0u : message.tapMs};
}

}
