// The input of VI:MP's own base (client/host).
#pragma once

#include "input.h"
#include "host_gamepad.h"
#include "../host/host.h"

namespace vimp::gamehost::input {

struct HostInput {
    template<KeyHandler Handler>
    static void subscribe() { host::addKeyboardHandler(&dispatch<Handler>); }

    template<KeyHandler Handler>
    static void unsubscribe() { host::removeKeyboardHandler(&dispatch<Handler>); }

    static void blockForFrame(FrameBlock block) {
        switch (block) {
        case FrameBlock::keyboard:
            host::blockInput(host::kBlockKeyboard);
            return;
        case FrameBlock::keyboardAndPadNavigation:
            host::blockInput(host::kBlockKeyboard | host::kBlockPadNav);
            return;
        }
    }

    [[nodiscard]] static bool gamepadSupported() { return true; }

    [[nodiscard]] static std::optional<GamepadState> readGamepad() {
        return detail::samplePad<host::PadState>(&host::readPads);
    }

private:
    template<KeyHandler Handler>
    static void dispatch(DWORD key, WORD repeats, BYTE scan, BOOL extended, BOOL alt, BOOL wasDown, BOOL isUp) {
        Handler({static_cast<std::uint32_t>(key), static_cast<std::uint16_t>(repeats),
                 static_cast<std::uint8_t>(scan), extended != 0, alt != 0, wasDown != 0, isUp != 0});
    }
};


}  // namespace vimp::gamehost::input
