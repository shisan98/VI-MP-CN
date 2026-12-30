// Decorate the native pause-map cursor caption only. The blip name, sidebar, radar and
// waypoint keep their single-line label. See docs/ENGINE-ADDRESSES.md for the call site.
#include "map_tooltip.h"
#include "map_hooks.h"
#include "native_blip_names.h"

#include <windows.h>
#include <atomic>
#include <cstdio>
#include <cstring>
#include <map>
#include <mutex>

namespace map_tooltip {
namespace {
using Caption = void (*)(void*, const char*, uint32_t);
using Resolve = const char* (*)(const char*, uint32_t);
std::atomic<void*> original{};
std::atomic<bool> ready{}, active{};
Resolve resolve = nullptr;
Log writeLine = nullptr;
struct Detail {
    char text[65]{};
    bool cash = false;
};
std::mutex guard;
std::map<int, Detail> details;

void disable(const char* reason) noexcept {
    active.store(false);
    if (ready.exchange(false) && writeLine) writeLine(reason);
}

template<size_t N> bool check(uintptr_t p, const char (&bytes)[N]) noexcept {
    __try { return std::memcmp(reinterpret_cast<void*>(p), bytes, N - 1) == 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int selected(void* cursor, const char* literal, uint32_t key) noexcept {
    __try {
        const auto* pin = *reinterpret_cast<const unsigned char**>(static_cast<unsigned char*>(cursor) + 0x60);
        if (!pin || *reinterpret_cast<const char* const*>(pin + 0xC0) != literal ||
            *reinterpret_cast<const uint32_t*>(pin + 0xC8) != key) return 0;
        return *reinterpret_cast<const int*>(pin + 0x140);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("disabled after a cursor access fault at 0x2325047");
        return 0;
    }
}

// The game copies the caption to its UI property before returning. Do not retain game strings.
// Allow only our own formatting tokens. Keep the whole original label or use the stock path.
bool compose(char (&out)[400], const char* literal, uint32_t key, const Detail& detail) noexcept {
    __try {
        const char* name = resolve(literal, key);
        if (!name || !*name || strnlen_s(name, 257) > 256) return false;
        // The title has a dedicated green dollar for tooltips. The overlay sprite
        // is padded and would look like a small badge next to the text.
        int n = std::snprintf(out, sizeof out, "%s~n~%s%s", name,
                              detail.cash ? "~BLIP_STYLE_TOOLTIP_CASH_DOLLAR~ " : "", detail.text);
        return n > 0 && n < static_cast<int>(sizeof out);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        disable("disabled after a label access fault at 0x232B930");
        return false;
    }
}

// The caption is laid out from the cursor's ScreenPosition, so it would move with every move of the mouse inside a
// blip. While the pointer is over a blip the cursor rests on the blip, as it does when the game moves it there itself
// (0x2325C40). The game keeps the real pointer at +0xA8 (0-1): it decides when to let go.
struct alignas(16) Vec4 { float v[4]; };
using MapOf = unsigned char* (*)(void*);                          // 0x2324020
using BlipWorld = bool (*)(void*, const void*, Vec4*);            // 0x2324BB0
using WorldToScreen = void (*)(void*, const Vec4*, float*);       // 0x2A7EB00
using ToPixels = float* (*)(void*, float*, const float*);         // 0x2324770
using SetFloat = void (*)(void*, float);                          // 0x23247B0
constexpr float kLetGo = 110.0f;  // in the map's 3840x2160 units, a little more than the game's own reach
uintptr_t gameImage = 0;
std::atomic<bool> resting{};

void restOnBlip(void* cursor) noexcept {
    if (!resting.load(std::memory_order_relaxed)) return;
    __try {
        auto* c = static_cast<unsigned char*>(cursor);
        const auto* pin = *reinterpret_cast<const unsigned char**>(c + 0x60);
        void* owner = *reinterpret_cast<void**>(c + 0x30);
        // A blip removed since the last hit test: its slot has another handle, or none.
        if (!pin || !owner || !*reinterpret_cast<const uint32_t*>(pin + 0x140) ||
            *reinterpret_cast<const uint32_t*>(pin + 0x140) != *reinterpret_cast<const uint32_t*>(c + 0x68) ||
            !*reinterpret_cast<void* const*>(pin + 0xB0)) return;
        unsigned char* map = reinterpret_cast<MapOf>(gameImage + 0x2324020)(owner);
        void* view = map ? *reinterpret_cast<void**>(map + 0x1C0) : nullptr;
        if (!view) return;
        Vec4 world{};
        float blip[4]{}, pointer[4]{};
        const float at[2] = {*reinterpret_cast<float*>(c + 0xA8), *reinterpret_cast<float*>(c + 0xAC)};
        reinterpret_cast<BlipWorld>(gameImage + 0x2324BB0)(cursor, pin, &world);
        reinterpret_cast<WorldToScreen>(gameImage + 0x2A7EB00)(view, &world, blip);
        reinterpret_cast<ToPixels>(gameImage + 0x2324770)(owner, pointer, at);
        const float dx = blip[0] - pointer[0], dy = blip[1] - pointer[1];
        const float off = dx * dx + dy * dy;
        if (!(off < 1e9f)) return;  // also not a number
        const float* to = off <= kLetGo * kLetGo ? blip : pointer;
        const auto set = reinterpret_cast<SetFloat>(gameImage + 0x23247B0);
        set(c + 0x140, to[0]);
        set(c + 0x144, to[1]);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        resting.store(false);
        if (writeLine) writeLine("the cursor no longer rests on blips: access fault");
    }
}

// The game puts the cursor where the pointer is after the caption, before it draws.
using PutCursor = void (*)(void*, const Vec4*);                   // 0x23246D0
using HitTest = void* (*)(void*, void*, float*);                  // 0x2324D50
std::atomic<void*> putCursorOriginal{}, hitTestOriginal{};

void putCursor(void* cursor, const Vec4* at) noexcept {
    reinterpret_cast<PutCursor>(putCursorOriginal.load())(cursor, at);
    restOnBlip(cursor);
}

// What is under the cursor is decided by the real pointer, not by the blip the cursor rests on: else it never lets go.
void* hitTest(void* cursor, void* out, float* at) noexcept {
    if (resting.load(std::memory_order_relaxed)) {
        __try {
            auto* c = static_cast<unsigned char*>(cursor);
            const float norm[2] = {*reinterpret_cast<float*>(c + 0xA8), *reinterpret_cast<float*>(c + 0xAC)};
            float pointer[4]{};
            reinterpret_cast<ToPixels>(gameImage + 0x2324770)(*reinterpret_cast<void**>(c + 0x30), pointer, norm);
            if (pointer[0] >= -1e5f && pointer[0] <= 1e5f && pointer[1] >= -1e5f && pointer[1] <= 1e5f) {
                const auto set = reinterpret_cast<SetFloat>(gameImage + 0x23247B0);
                set(c + 0x140, at[0] = pointer[0]);
                set(c + 0x144, at[1] = pointer[1]);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) {
            resting.store(false);
            if (writeLine) writeLine("the cursor no longer rests on blips: access fault");
        }
    }
    return reinterpret_cast<HitTest>(hitTestOriginal.load())(cursor, out, at);
}

void caption(void* cursor, const char* label, uint32_t key) noexcept {
    restOnBlip(cursor);
    const auto next = reinterpret_cast<Caption>(original.load());
    if (active.load(std::memory_order_relaxed) && ready.load(std::memory_order_relaxed)) {
        const int id = selected(cursor, label, key);
        Detail detail;
        if (id > 0) {
            std::lock_guard lock(guard);
            if (auto it = details.find(id); it != details.end()) detail = it->second;
        }
        char text[400];
        if (detail.text[0] && compose(text, label, key, detail)) return next(cursor, text, key);
    }
    next(cursor, label, key);
}
} // namespace

const char* init(uintptr_t image, uint32_t build, Log log) noexcept {
    if (ready.load()) return nullptr;
    if (!image || build != 1794606036u || image > UINTPTR_MAX - 0x232B940) return "unsupported game build";
    if (!check(image + 0x2323356, "\x48\x89\xf1\x48\x8b\x56\x60\xe8\xae\x1c\x00\x00"))
        return "caption check failed at 0x2323356";
    if (!check(image + 0x232503A, "\x48\x8b\x97\xc0\x00\x00\x00\x48\x89\xf1\x41\x89\xd8"))
        return "caption check failed at 0x232503A";
    if (!check(image + 0x23259A0, "\x56\x57\x48\x83\xec\x28\x48\x89\xce\x48\x89\xd1\x44\x89\xc2\xe8\x7c\x5f\x00\x00"))
        return "caption check failed at 0x23259A0";
    if (!check(image + 0x232B930, "\x48\x85\xc9\x74\x04\x48\x89\xc8\xc3\x85\xd2\x74\x09\x89\xd1"))
        return "caption check failed at 0x232B930";
    resolve = reinterpret_cast<Resolve>(image + 0x232B930);
    writeLine = log;
    gameImage = image;
    resting.store(image <= UINTPTR_MAX - 0x2A7EC00 &&
                  check(image + 0x2324020, "\x56\x57\x48\x83\xec\x28\xe8\x45\x9c\xfe\x02\x48\x8d\x7c\x24\x24") &&
                  check(image + 0x2324BB0, "\x56\x57\x55\x53\x48\x83\xec\x38\x48\x89\xcb\x48\x8b\x8a\xb0\x00\x00\x00") &&
                  check(image + 0x2324770, "\x56\x57\x53\x48\x83\xec\x30\x4c\x89\xc6\x48\x89\xd7\xe8\x3e\xfc\xff\xff") &&
                  check(image + 0x23247B0, "\x45\x31\xc0\xe9\xe8\x47\x06\xfe") &&
                  check(image + 0x2325CAF, "\xe8\x4c\x8e\x75\x00"));
    if (resting.load()) {
        resting.store(false);
        const char* error = map_hooks::redirect(image, build, 0x2323009, 0x2324D50, reinterpret_cast<void*>(hitTest), hitTestOriginal);
        if (!error) error = map_hooks::detour(image, build, 0x23246D0, std::string_view("\x56\x57\x53\x48\x83\xEC\x50", 7),
                                              reinterpret_cast<void*>(putCursor), putCursorOriginal);
        if (error && log) log(error);
        resting.store(!error);
    } else if (log) {
        log("the cursor does not rest on blips: check failed");
    }
    if (auto error = map_hooks::redirect(image, build, 0x2325047, 0x23259A0,
                                          reinterpret_cast<void*>(caption), original)) return error;
    ready.store(true);
    return nullptr;
}

void forget(int handle) noexcept {
    std::lock_guard lock(guard);
    details.erase(handle);
    if (details.empty()) active.store(false);
}

const char* set(int handle, std::string_view text, std::string_view icon) noexcept {
    if (handle <= 0) return "invalid_handle";
    if (icon != "none" && icon != "cash") return "invalid_icon";
    if (text.size() >= sizeof(Detail::text) ||
        (!text.empty() && !native_blip_names::validText(text.data(), text.size()))) return "invalid_text";
    if (!ready.load()) return "unsupported";
    if (text.empty()) {
        forget(handle);
        return nullptr;
    }
    Detail detail;
    std::memcpy(detail.text, text.data(), text.size());
    detail.cash = icon == "cash";
    try {
        std::lock_guard lock(guard);
        details.insert_or_assign(handle, detail);
        active.store(true);
        return nullptr;
    } catch (...) { return "map_storage"; }
}
} // namespace map_tooltip
