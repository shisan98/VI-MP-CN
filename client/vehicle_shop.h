// Local tuning on the game script thread, independent of the vehicle sync switches.
// Included by vimp.cpp after sharedVehicleNet. Layout and provenance: docs/ENGINE-ADDRESSES.md.
// Queue layout and linked-item fit adapted from 0x000NULL/vicehook, src/vehparts.cpp @ a91d045.
// Copyright (c) 2026 Ethan Aldrich, MIT (third_party/licenses/ViceHook-LICENSE.txt).
// Changed: guarded RVAs, VM-owned captures, validated differences and per-call local flag undo.
#pragma once

namespace vehicle_shop {
constexpr GameFn kSlots{0x03816DB0, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x38}, "tuning slots"};
constexpr GameFn kOptions{0x03817190, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x48}, "slot options"};
constexpr GameFn kFree{0x04D9C130, {0xE9,0x1B,0x00,0x00,0x00,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}, "tuning list release"};
constexpr GameFn kRead{0x01244DC0, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x53,0x48,0x83,0xEC,0x30,0x48}, "fitted item"};
constexpr uint32_t kKitAt = 0x2E0, kCountAt = 0x304, kItemsAt = 0x308, kHashAt = 0x20;
constexpr uint32_t kCatalogue = 0xAB83EB8, kRecords = 0xAB83EC0;
constexpr GameFn kInstall{0x03D1E560, {0x41,0x57,0x41,0x56,0x41,0x55,0x41,0x54,0x56,0x57,0x55,0x53,0x48,0x81,0xEC,0x58}, "install definition"};
constexpr GameFn kRemove{0x03D1E200, {0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x68,0x48,0x89,0xCE,0x48}, "remove definition"};
constexpr GameFn kEnter{0x4B40, {0x41,0x57,0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x28,0x8B,0x69,0x1C,0x48}, "tuning lock"};
constexpr GameFn kLeave{0x4D9DAB0, {0x48,0x8B,0x01,0xFF,0x49,0x10,0x75,0x2A,0x49,0xB8,0x00,0x00,0x00,0x00,0xFF,0xFF}, "tuning unlock"};
constexpr uintptr_t kGuard = 0xAAD44E0;
constexpr uint32_t kStandalone = 0x19;
constexpr uint64_t kGetItemSlot = 0xAC7E989CA0303B7Aull;  // (item): the slot it fits in, -1 none

struct GameList {
    uint32_t capacity, count;
    uintptr_t data, reserved[2];
};
static_assert(sizeof(GameList) == 32);

bool faulted = false;
const char* fault() {
    if (!faulted) logf("vehicle tuning: engine call faulted, disabled for this process");
    faulted = true;
    return "tuning engine fault";
}

struct Shop {
    Vehicle vehicle;
    uintptr_t base = 0, component = 0;
    uint32_t id = 0;
    // Set exclusively by the negotiated receiver for a verified kit on this local copy.
    // All script entry points leave this zero and must own a shared vehicle.
    uint16_t copyNet = 0;

    const char* open() {
        if (faulted) return "tuning disabled after engine fault";
        base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
        if (!base || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u || !headMatches(base, kObjectFromRef) ||
            !headMatches(base, vsync::kLookComp) || !headMatches(base, kRead) ||
            !headMatches(base, kSlots) || !headMatches(base, kOptions) || !headMatches(base, kFree))
            return "unverified game build";
        __try {
            uintptr_t object = 0;
            if (!vehicle.valid() || !vehicleObject(vehicle, object, id) || !plausiblePtr(object) ||
                !entity_view::exists(vehicle)) return "invalid vehicle";
            component = reinterpret_cast<uintptr_t (*)(uint32_t)>(base + vsync::kLookComp.rva)(id);
            if (!plausiblePtr(component)) return "vehicle has no tuning component";
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return nullptr;
    }

    bool writable() const {
        if (copyNet) {
            const auto it = g_remotes.find(copyNet);
            return it != g_remotes.end() && it->second.kind == ENTITY_VEHICLE && !it->second.left &&
                   it->second.spawned && it->second.ped == vehicle;
        }
        bool shared = false;
        const uint16_t net = sharedVehicleNet(vehicle, shared);
        const auto owner = g_netOwner.find(net);
        return !shared || (net && g_myId > 0 && owner != g_netOwner.end() && owner->second == g_myId);
    }

    const char* identity(tuning::Snapshot& out) const {
        __try {
            out.model = vehicleModelOf(vehicle, false);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        if (!out.model || !readU32(component + kKitAt, out.kit) ||
            !readU32(component + vsync::kPresetAt, out.preset)) return "unreadable tuning identity";
        return nullptr;
    }

    const char* installed(tuning::Hashes& out) const {
        uintptr_t definitions = 0;
        uint32_t count = 0;
        if (!readU32(component + kCountAt, count) || count > tuning::kMaxInstalled ||
            !readU64(component + kItemsAt, definitions) || (count && !plausiblePtr(definitions)))
            return "invalid fitted item list";
        out.resize(count);
        for (size_t i = 0; i < count; ++i) {
            uintptr_t def = 0;
            if (!readU64(definitions + i * sizeof def, def) || !plausiblePtr(def) ||
                !readU32(def + kHashAt, out[i])) return "unreadable fitted item";
        }
        return nullptr;
    }

    const char* waiting(bool& pending) const {
        pending = false;
        for (auto offset : {0x288, 0x290}) {
            uintptr_t queue = 0;
            uint32_t n = 0;
            if (!readU64(component + offset, queue) || (queue && (!plausiblePtr(queue) ||
                !readU32(queue + 0xC, n) || n > 4096))) return "invalid tuning queue";
            if (n) pending = true;
        }
        return nullptr;
    }

    // Trust the catalogue only when it points back to an actual fitted record.
    template<class Visit>
    bool catalogueEach(Visit visit) const {
        uintptr_t catalogue = 0, records = 0, offsets = 0, definitions = 0, anchor = 0;
        uint32_t count = 0, fitted = 0;
        if (!readU32(component + kCountAt, fitted) || !fitted || fitted > tuning::kMaxInstalled ||
            !readU64(component + kItemsAt, definitions) || !plausiblePtr(definitions) ||
            !readU64(definitions, anchor) || !plausiblePtr(anchor) ||
            !readU64(base + kCatalogue, catalogue) || !plausiblePtr(catalogue) ||
            !readU64(base + kRecords, records) || !plausiblePtr(records) ||
            !readU32(catalogue + 0x14, count) || !count || count > 262144 ||
            !readU64(catalogue + 0x18, offsets) || !plausiblePtr(offsets)) return false;
        tuning::Hashes table(count);
        if (!readBytes(offsets, table.data(), count * sizeof(uint32_t))) return false;
        bool anchored = false;
        for (auto off : table) {
            if (off && records + off == anchor) { anchored = true; break; }
        }
        if (!anchored) return false;
        for (auto off : table) {
            if (!off) continue;
            const uintptr_t definition = records + off;
            uint8_t alone = 0;
            uint32_t hash = 0;
            if (!plausiblePtr(definition) || !readBytes(definition + kStandalone, &alone, 1) || alone > 1 ||
                !readU32(definition + kHashAt, hash)) return false;
            if (hash && !visit(hash, definition, alone)) return false;
        }
        return true;
    }

    bool links(tuning::Hashes& linked) const {
        tuning::Hashes result;
        if (!catalogueEach([&](uint32_t hash, uintptr_t, bool alone) {
            if (!alone) result.push_back(hash);
            return true;
        })) return false;
        linked.swap(result);
        return true;
    }

    using Records = std::map<uint32_t, uintptr_t>;
    const char* apply(const tuning::Snapshot& now, const tuning::Hashes& remove,
                      const tuning::Hashes& add) const;

    const char* unchanged(const tuning::Snapshot& before) const {
        Shop after{vehicle};
        if (auto error = after.open()) return error;
        tuning::Snapshot check;
        if (auto error = after.identity(check)) return error;
        if (auto error = after.installed(check.installed)) return error;
        if (id != after.id || component != after.component || before.model != check.model ||
            before.kit != check.kit || before.preset != check.preset || before.installed != check.installed)
            return "tuning changed while reading";
        return nullptr;
    }

    const char* read(uint32_t hash, uint32_t& item) const {
        __try {
            item = 0;
            reinterpret_cast<void (*)(uint32_t*, uint32_t, uint32_t)>(base + kRead.rva)(&item, id, hash);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return nullptr;
    }

    const char* query(uint32_t slot, GameList& items) const {
        __try {
            if (slot)
                reinterpret_cast<void (*)(uint32_t, uint32_t, GameList*)>(base + kOptions.rva)(id, slot, &items);
            else
                reinterpret_cast<void (*)(uint32_t, GameList*)>(base + kSlots.rva)(id, &items);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return nullptr;
    }

    const char* release(uintptr_t data) const {
        __try {
            reinterpret_cast<void (*)(uintptr_t)>(base + kFree.rva)(data);
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return nullptr;
    }

    const char* list(uint32_t slot, tuning::Hashes& out) const {
        GameList items{};
        if (auto error = query(slot, items)) return error;
        if (items.data && !plausiblePtr(items.data)) return "invalid tuning list address";
        const bool valid = items.count <= items.capacity && (!items.count || items.data) &&
                           items.count <= (slot ? tuning::kMaxItems : tuning::kMaxSlots);
        bool copied = false;
        if (valid) {
            out.resize(items.count);
            copied = out.empty() || readBytes(items.data, out.data(), out.size() * sizeof(uint32_t));
        }
        // Even an empty or oversized result may own a buffer. Use the game's allocator.
        if (items.data) {
            if (auto error = release(items.data)) return error;
        }
        if (!valid) return "invalid tuning list size";
        return copied ? nullptr : "unreadable tuning list";
    }

    const char* replace(uint32_t old, uint32_t item) const {
        const vimp::gamehost::NativeId native{item ? vsync::kFitModItem : vsync::kRemoveModItem};
        if (!vimp::gamehost::has_native(native))
            return "tuning native unavailable";
        __try {
            if (!item) gta::invoke<void>(vsync::kRemoveModItem, vehicle, static_cast<uint64_t>(old));
            else if (!vsync::fitMod(vehicle, item)) return fault();
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return nullptr;
    }
};

#include "vehicle_refit.h"

tuning::Pace<Entity> pace;

// The slot an item fits in, 0 for something that is not an item.
uint32_t slotOf(uint32_t item) {
    constexpr vimp::gamehost::NativeId native{kGetItemSlot};
    if (!item || faulted || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u || !vimp::gamehost::has_native(native)) return 0;
    __try {
        const uint32_t slot = gta::invoke<uint32_t>(kGetItemSlot, static_cast<uint64_t>(item));
        return slot == UINT32_MAX ? 0 : slot;
    } __except (EXCEPTION_EXECUTE_HANDLER) { fault(); }
    return 0;
}

const char* restore(Entity vehicle, const tuning::Equipment& saved) {
    if (pace.recent(vehicle, nowMs())) return "tuning pending";
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    if (auto error = tuning::restore(shop, saved)) return error;
    pace.replaced(vehicle, nowMs());
    return nullptr;
}

const char* get(Entity vehicle, tuning::Snapshot& out) {
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    if (auto error = tuning::snapshot(shop, out)) return error;
    if (pace.waiting(vehicle)) out.pending = true;
    return nullptr;
}

const char* getSlot(Entity vehicle, uint32_t slot, uint32_t& item) {
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    return tuning::current(shop, slot, item);
}

const char* setPart(Entity vehicle, uint32_t slot, uint32_t item) {
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    if (auto error = tuning::change(shop, slot, item, false)) return error;
    pace.put(vehicle, {slot, item});
    return nullptr;
}

const char* fit(Entity vehicle, const tuning::Change& change) {
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    return tuning::change(shop, change.slot, change.item);
}
}  // namespace vehicle_shop
