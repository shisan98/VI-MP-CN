#pragma once

#include <cstdint>
#include <vector>

// The game owns all UI objects. Only pass handles and text keys across callbacks.
namespace map_heap {
// Lua can supply just the low word of a native 64-bit UI asset key. Freeroam and
// progression can omit entire filters before the first map opening.
inline uint64_t resolveTabPicture(uint64_t icon, const std::vector<uint64_t>& stock) noexcept {
    if (icon > UINT32_MAX) return icon;
    for (const auto picture : stock)
        if (picture > UINT32_MAX && static_cast<uint32_t>(picture) == icon) return picture;

    // The upper word is specific to each asset. The catalog test verifies
    // these keys against the filter names with the game's name hash.
    constexpr uint64_t pictures[] = {
        0x15FC66AFA273BAB9ull, // filter_personal
        0x101C585E0968CE4Aull, // filter_story
        0x4A67FF81EF408E04ull, // filter_opportunities
        0x68B3AFA5D8EFC63Cull, // filter_activities
        0x48DCDF98429DEDB6ull, // filter_vehicles
        0xE5ADBD2BBBC532C0ull, // filter_weapons
        0x5015564CEC66FD5Bull, // filter_shop_clothing
        0x7B2600BEBA160184ull, // filter_shop_food
    };
    for (const auto picture : pictures)
        if (static_cast<uint32_t>(picture) == icon) return picture;
    return icon;
}

struct Tab {
    uint32_t label;
    uint64_t picture;
    bool marked = false;
    uint32_t iconColor = UINT32_MAX, highlightColor = UINT32_MAX;
};
struct Visible {
    uint32_t id;      // Stable title row ID, independent of the visible position.
    uint32_t label;
    int custom;      // Index in the supplied tabs or -1 for a native tab.
};
enum class Kind { Marker, Group, Heading, Section };
struct Row { Kind kind; uint32_t value; uint32_t symbol = 0; };

// Null on success. A different game build leaves all writes disabled.
using FaultHandler = void (*)(const char*) noexcept;
const char* init(uintptr_t image, uint32_t build, FaultHandler onFault) noexcept;
bool onRegister(void* cell) noexcept;    // After register_object.
void onUnregister(void* cell) noexcept;   // Before unregister_object.
void onType(void* cell) noexcept;         // Before register_type overwrites the argument.
unsigned observe() noexcept;
bool refresh() noexcept;
bool active() noexcept;
bool owner() noexcept;
bool install(const std::vector<Tab>& tabs, const std::vector<uint32_t>& hidden,
             std::vector<Visible>& visible) noexcept;
// False if the title filled its filter list again (the player came back from another page of the menu), so
// the tabs added by install() are gone. On the map script.
bool intact() noexcept;
// Forgets the rows of this opening, to install them again in the list the title filled.
void renew() noexcept;
// Takes the map source that the current script already registered. False if this script has none.
bool adopt() noexcept;
// False means the translated index was unsafe. Never forward it unconditionally.
bool deliver(uint32_t requiredCount, void (*original)(const uint32_t*, const uint32_t*),
             const uint32_t* listener, const uint32_t* event) noexcept;
bool show(uint32_t category, uint32_t heading, const std::vector<Row>& rows,
          uint32_t focus, bool moved) noexcept;
// Whether the list's own button (right, E) can be pressed. The title turns it off when the player is on the list.
bool allowEnter(bool on) noexcept;
bool restore() noexcept; // Return just the marker list to the game.
// Rows for a list too long for the screen, instead of the title's delegate. False: call the delegate.
bool supply(uintptr_t delegate, uint32_t first, uint32_t end) noexcept;
// True if the game replaced the custom strip and it needs refreshing.
bool realize(uintptr_t delegate, uint32_t first, uint32_t end) noexcept;
const char* error() noexcept;
} // namespace map_heap
