// Script-facing vehicle tuning. Only values, never game pointers or Lua indices.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace tuning {
using Hashes = std::vector<uint32_t>;
struct Slot {
    uint32_t hash = 0, item = 0;
    Hashes options;
};
struct Equipment {
    uint64_t model = 0;
    uint32_t kit = 0, preset = 0;
    Hashes installed;
};
struct Snapshot : Equipment {
    bool pending = false;
    Hashes linkedOnly;
    bool linksKnown = false;
    std::vector<Slot> slots;
};

// Bound game allocations copied into a single script result. Never truncate a catalogue.
constexpr uint32_t kMaxSlots = 2048, kMaxInstalled = 2048, kMaxItems = 131072;

inline bool contains(const Hashes& list, uint32_t hash) {
    return std::find(list.begin(), list.end(), hash) != list.end();
}

// Removal addresses a definition by hash, not by instance. Reject ambiguous
// collections rather than silently collapsing two fitted parts into one.
inline const char* validate(const Equipment& state) {
    if (!state.model || state.installed.empty()) return "tuning unavailable";
    if (state.installed.size() > kMaxInstalled || contains(state.installed, 0))
        return "invalid tuning equipment";
    Hashes sorted = state.installed;
    std::sort(sorted.begin(), sorted.end());
    if (std::adjacent_find(sorted.begin(), sorted.end()) != sorted.end())
        return "duplicate tuning item";
    return nullptr;
}

template<class Shop>
const char* restore(Shop& shop, const Equipment& saved) {
    if (!shop.writable()) return "not controlled";
    if (auto error = validate(saved)) return error;
    Snapshot now;
    if (auto error = shop.identity(now)) return error;
    if (now.model != saved.model) return "different model";
    if (auto error = shop.waiting(now.pending)) return error;
    if (now.pending) return "tuning pending";
    if (now.kit != saved.kit) return "different kit";
    if (now.preset != saved.preset) return "different preset";
    if (auto error = shop.installed(now.installed)) return error;
    if (auto error = validate(now)) return error;
    Hashes remove, add;
    for (auto item : now.installed)
        if (!contains(saved.installed, item)) remove.push_back(item);
    for (auto item : saved.installed)
        if (!contains(now.installed, item)) add.push_back(item);
    if (remove.empty() && add.empty()) return nullptr;
    return shop.apply(now, remove, add);
}

// A kit can change as a result of a fit. Always query the actual vehicle, including on writes.
template<class Shop>
const char* snapshot(Shop& shop, Snapshot& result) {
    Hashes slots;
    if (auto error = shop.identity(result)) return error;
    if (auto error = shop.installed(result.installed)) return error;
    result.linksKnown = shop.links(result.linkedOnly);
    if (auto error = shop.list(0, slots)) return error;
    if (slots.size() > kMaxSlots) return "too many tuning slots";
    size_t remaining = kMaxItems;
    result.slots.reserve(slots.size());
    for (uint32_t hash : slots) {
        if (!hash) return "invalid slot list";
        Slot& slot = result.slots.emplace_back();
        slot.hash = hash;
        if (auto error = shop.read(hash, slot.item)) return error;
        if (auto error = shop.list(hash, slot.options)) return error;
        if (slot.options.size() > remaining) return "too many tuning options";
        remaining -= slot.options.size();
    }
    if (auto error = shop.unchanged(result)) return error;
    return shop.waiting(result.pending);
}

template<class Shop>
const char* current(Shop& shop, uint32_t slot, uint32_t& item) {
    Hashes slots;
    if (auto error = shop.list(0, slots)) return error;
    if (!slot || !contains(slots, slot)) return "slot not on this vehicle";
    return shop.read(slot, item);
}

// `submit` false: only whether the vehicle could take it now.
template<class Shop>
const char* change(Shop& shop, uint32_t slot, uint32_t item, bool submit = true) {
    if (!shop.writable()) return "not vehicle owner";
    uint32_t old = 0;
    if (auto error = current(shop, slot, old)) return error;
    if (old == item) return nullptr;
    if (item) {
        Hashes options;
        if (auto error = shop.list(slot, options)) return error;
        if (!contains(options, item)) return "part not offered for this slot";
    }
    Hashes linked;
    if (shop.links(linked) && contains(linked, item ? item : old))
        return "part requires a preset";
    // Let the game resolve replacements. A refused fit must not first strip the car.
    return submit ? shop.replace(old, item) : nullptr;
}
}  // namespace tuning
