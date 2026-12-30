#pragma once
// Keeps the mouse from the game while a resource page holds the cursor (without SetNuiFocusKeepInput), or while a
// resource asks with SetGameMouseBlocked(true): the camera does not turn and clicks do not reach the game.
//
// nui_surface.cpp holds WM_INPUT back from the game's window, but a layer can read the raw mouse on a window and a
// thread of its own: VODKA (larp-hle, mouselook.rs) registers the mouse with RIDEV_INPUTSINK on an HWND_MESSAGE
// window and reads each WM_INPUT with GetRawInputData, and polls the buttons with GetAsyncKeyState (gameinput/mnk.rs).
// So the reads themselves are filtered: every import of user32's GetRawInputData and GetRawInputBuffer in the game's
// and the layer's modules points at mouseblock.cpp (found by name: another mod may have pointed it at its own hook
// first, which the hook then calls), which takes a mouse report's motion, buttons and wheel out while
// the mouse is the page's; the buttons' GetAsyncKeyState goes through phone.h's keyfilter, which already owns that
// import. VI:MP never registers raw input itself: VODKA's thread hands the mouse back to the game window if another
// component registers it.
//
// This header is the part without Windows calls of its own (tested by mouseblock_test.cpp).
#include <windows.h>

#include <cstdarg>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace mouseblock {

// The ways a game or layer reads the mouse that are filtered here.
enum Route { R_RAW_DATA, R_RAW_BUFFER, R_BUTTON_POLL, R_COUNT };

inline const char* routeName(int r) {
    switch (r) {
        case R_RAW_DATA: return "GetRawInputData";
        case R_RAW_BUFFER: return "GetRawInputBuffer";
        case R_BUTTON_POLL: return "GetAsyncKeyState";
        default: return "?";
    }
}

// What was held back from the game while the mouse was the page's.
struct Held {
    uint64_t reports[R_COUNT] = {};  // raw mouse reports emptied (data, buffer); button polls answered "up" (poll)
    int dx = 0, dy = 0;              // the relative motion taken out, signed
    uint64_t motion = 0;             // |dx| + |dy| of the relative motion taken out, in mouse counts
    uint64_t buttons = 0;            // button downs and ups taken out of raw reports
    uint64_t wheel = 0;              // wheel notches taken out of raw reports (vertical and horizontal)
    bool any() const {
        for (uint64_t n : reports)
            if (n) return true;
        return false;
    }
    void add(const Held& o) {
        for (int r = 0; r < R_COUNT; ++r) reports[r] += o.reports[r];
        dx += o.dx;
        dy += o.dy;
        motion += o.motion;
        buttons += o.buttons;
        wheel += o.wheel;
    }
};

inline bool isMouseButtonVk(int vk) {
    return vk == VK_LBUTTON || vk == VK_RBUTTON || vk == VK_MBUTTON || vk == VK_XBUTTON1 || vk == VK_XBUTTON2;
}

// The button downs and ups in a report's usButtonFlags (the wheel's two flags are not buttons).
inline int buttonChanges(USHORT flags) {
    const USHORT b = flags & ~static_cast<USHORT>(RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL);
    int n = 0;
    for (USHORT bit = 1; bit && bit <= RI_MOUSE_BUTTON_5_UP; bit = static_cast<USHORT>(bit << 1))
        if (b & bit) ++n;
    return n;
}

// Takes a mouse report's motion, buttons and wheel out, counting them into `held` under `route`. An absolute report
// (a tablet, a remote desktop) becomes a relative one that moves nothing, not a jump to the corner. A keyboard's or
// another device's report is left alone. Returns whether it was a mouse's.
inline bool scrub(RAWINPUT& ri, Held& held, int route) {
    if (ri.header.dwType != RIM_TYPEMOUSE) return false;
    RAWMOUSE& m = ri.data.mouse;
    if (!(m.usFlags & MOUSE_MOVE_ABSOLUTE)) {
        held.dx += m.lLastX;
        held.dy += m.lLastY;
        held.motion += std::labs(m.lLastX) + std::labs(m.lLastY);
    }
    held.buttons += buttonChanges(m.usButtonFlags);
    if (m.usButtonFlags & (RI_MOUSE_WHEEL | RI_MOUSE_HWHEEL)) {
        const int notches = std::abs(static_cast<SHORT>(m.usButtonData)) / WHEEL_DELTA;
        held.wheel += notches > 0 ? notches : 1;  // a precise wheel sends less than a notch at a time
    }
    m.usFlags = static_cast<USHORT>(m.usFlags & ~(MOUSE_MOVE_ABSOLUTE | MOUSE_VIRTUAL_DESKTOP));
    m.lLastX = 0;
    m.lLastY = 0;
    m.ulButtons = 0;  // usButtonFlags and usButtonData
    m.ulRawButtons = 0;
    ++held.reports[route];
    return true;
}

// GetRawInputData's answer to RID_INPUT: `got` bytes (or (UINT)-1) in `data`. Empties it if it is a whole mouse
// report.
inline bool scrubData(void* data, UINT got, Held& held) {
    if (!data || got == static_cast<UINT>(-1) || got < offsetof(RAWINPUT, data) + sizeof(RAWMOUSE)) return false;
    return scrub(*static_cast<RAWINPUT*>(data), held, R_RAW_DATA);
}

// GetRawInputBuffer's answer: `count` reports in a buffer of `bytes`, each starting where the one before ends,
// aligned as NEXTRAWINPUTBLOCK aligns it. Never reads past `bytes`, nor a report whose size makes no sense. Returns
// the mouse reports found; they are emptied only with `take`.
inline int scrubBuffer(void* buffer, UINT count, UINT bytes, Held& held, bool take = true) {
    if (!buffer || count == static_cast<UINT>(-1)) return 0;
    auto* at = static_cast<uint8_t*>(buffer);
    auto* end = at + bytes;
    int n = 0;
    for (UINT i = 0; i < count; ++i) {
        if (end - at < static_cast<ptrdiff_t>(sizeof(RAWINPUTHEADER))) break;
        auto* ri = reinterpret_cast<RAWINPUT*>(at);
        const DWORD size = ri->header.dwSize;
        if (size < sizeof(RAWINPUTHEADER) || size > static_cast<size_t>(end - at)) break;
        if (ri->header.dwType == RIM_TYPEMOUSE && size >= offsetof(RAWINPUT, data) + sizeof(RAWMOUSE)) {
            if (take) scrub(*ri, held, R_RAW_BUFFER);
            ++n;
        }
        const uintptr_t next = (reinterpret_cast<uintptr_t>(at) + size + sizeof(void*) - 1) & ~(sizeof(void*) - 1);
        at = reinterpret_cast<uint8_t*>(next);
    }
    return n;
}

// The log line when the mouse goes back to the game: how long it was kept from it and why, and what the game asked
// for meanwhile. Nothing read in a second or more usually means the mouse did not move (a layer reads it only when it
// does); with the camera turning all the same, the game reads it another way.
inline std::string summary(const Held& h, uint64_t ms, const std::string& why) {
    char line[512];
    if (!h.any()) {
        snprintf(line, sizeof line,
                 "mouse: back to the game after %.1f s (%s); it read nothing through GetRawInputData, "
                 "GetRawInputBuffer or GetAsyncKeyState meanwhile%s",
                 ms / 1000.0, why.c_str(),
                 ms >= 1000 ? " (the mouse did not move; or, if the camera turned all the same, the game reads the "
                              "mouse another way)"
                            : "");
        return line;
    }
    snprintf(line, sizeof line,
             "mouse: back to the game after %.1f s (%s); held back: %llu raw report(s) through GetRawInputData, %llu "
             "through GetRawInputBuffer (motion %llu counts, %llu button change(s), %llu wheel notch(es)), %llu "
             "button poll(s) through GetAsyncKeyState",
             ms / 1000.0, why.c_str(), static_cast<unsigned long long>(h.reports[R_RAW_DATA]),
             static_cast<unsigned long long>(h.reports[R_RAW_BUFFER]), static_cast<unsigned long long>(h.motion),
             static_cast<unsigned long long>(h.buttons), static_cast<unsigned long long>(h.wheel),
             static_cast<unsigned long long>(h.reports[R_BUTTON_POLL]));
    return line;
}

// Why the mouse is the page's: a page with the cursor first, else the resource that called SetGameMouseBlocked(true)
// (empty: none). Empty when it is the game's.
inline std::string reason(bool pageHasCursor, const std::string& blockedBy) {
    if (pageHasCursor) return "a page holds the cursor";
    if (!blockedBy.empty()) return "SetGameMouseBlocked by " + blockedBy;
    return "";
}

// What a hook calls in place of an import entry of GetRawInputData or GetRawInputBuffer that holds `held`: user32's
// own function `real` when the entry holds it, or holds an older client's hook (`olderClient`, importhook.h: its
// state is nobody's now); else what another mod put there before us (Kerosene points VODKA's GetRawInputData at a stub
// of its own), so that mod goes on seeing the reads. 0: the entry is left alone (empty, or ours already).
inline uintptr_t nextFor(uintptr_t held, uintptr_t real, uintptr_t hook, bool olderClient) {
    if (!held || held == hook) return 0;
    if (held == real || olderClient) return real;
    return held;
}

// A module [lo, hi) whose import held another mod's hook: reads from its code go on to `next`.
struct Chain {
    uintptr_t lo = 0, hi = 0, next = 0;
};

// What a hook calls for a read whose return address is `caller`: the chain of the module it lies in, else `real`.
inline uintptr_t nextOf(const Chain* chains, int n, uintptr_t caller, uintptr_t real) {
    for (int i = 0; i < n; ++i)
        if (caller >= chains[i].lo && caller < chains[i].hi) return chains[i].next;
    return real;
}

// ---- mouseblock.cpp: the hooks ---------------------------------------------------------------------------------
// True only while the game's raw mouse reader is filtered.
bool filteringMouse();
// The motion kept from the game since the last call: moves the F8 console's cursor while the game hides or holds
// Windows' own.
void takeMotion(int& dx, int& dy);
// The log (vimp.cpp's), once at start.
void init(void (*log)(const char*));
// Every frame, on the game's thread: whether the mouse is the page's now (`pageHasCursor`: a page holds the cursor
// without keepInput; `blockedBy`: a resource with SetGameMouseBlocked(true)). Points new modules' imports at the hooks
// (every 2 s for the first minute, then every 30 s) and writes the log lines.
void step(bool pageHasCursor, const std::string& blockedBy, uint64_t now);
// GetAsyncKeyState for the game, from keyfilter::hook (phone.h): whether a mouse button the game asked about must read
// "up". `caller` is the game's return address, for the log's first line about this route.
bool hideButton(int vk, SHORT real, void* caller);
// vimp.dll unloads while the game goes on: every import pointed at the hooks goes back to what it held (user32's, or
// another mod's hook).
void restore();

}  // namespace mouseblock
