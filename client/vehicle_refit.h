// Included inside vehicle_shop. Adapted from 0x000NULL/vicehook, src/vehparts.cpp @ a91d045.
// Copyright (c) 2026 Ethan Aldrich, MIT (third_party/licenses/ViceHook-LICENSE.txt).
// Changed: preflight the complete delta, resolve fitted records again under the game lock,
// scope each temporary standalone flag to a single call, never take definitions from Lua.
#pragma once

using LockFn = void (*)(uintptr_t);
using InstallFn = void (*)(uintptr_t, uintptr_t, uint32_t, uint8_t);
using RemoveFn = void (*)(uintptr_t, uint32_t, uint32_t);

bool usableFlag(uintptr_t definition) {
    auto flag = reinterpret_cast<const uint8_t*>(definition + kStandalone);
    if (*flag == 1) return true;
    MEMORY_BASIC_INFORMATION memory{};
    return !*flag && VirtualQuery(flag, &memory, sizeof memory) &&
           memory.State == MEM_COMMIT && (memory.Protect == PAGE_READWRITE ||
                                          memory.Protect == PAGE_EXECUTE_READWRITE);
}

// Only zero flags need to be restored. Do not retain addresses between calls.
struct Marked {
    volatile uint8_t* flags[tuning::kMaxInstalled];
    size_t count = 0;
    void enable(uintptr_t definition) {
        auto flag = reinterpret_cast<volatile uint8_t*>(definition + kStandalone);
        if (!*flag) {
            flags[count++] = flag;
            *flag = 1;
        }
    }
    void reset() {
        while (count) *flags[--count] = 0;
    }
};

struct Refit {
    const Shop& shop;
    const tuning::Snapshot& now;
    const Shop::Records& records;
    const tuning::Hashes& remove;
    const tuning::Hashes& add;

    const char* locked() const {
        uintptr_t object = 0;
        uint32_t id = 0;
        if (!vehicleObject(shop.vehicle, object, id) || shop.id != id ||
            reinterpret_cast<uintptr_t (*)(uint32_t)>(shop.base + vsync::kLookComp.rva)(id) != shop.component)
            return "vehicle changed before restore";
        bool pending = false;
        if (auto error = shop.waiting(pending)) return error;
        if (pending) return "tuning pending";
        uint32_t count = 0, kit = 0, preset = 0;
        uintptr_t list = 0;
        if (!readU32(shop.component + kKitAt, kit) || kit != now.kit ||
            !readU32(shop.component + vsync::kPresetAt, preset) || preset != now.preset ||
            !readU32(shop.component + kCountAt, count) || count != now.installed.size() ||
            !readU64(shop.component + kItemsAt, list) || !plausiblePtr(list))
            return "tuning changed before restore";
        for (auto& pair : records) {
            uint32_t hash = 0;
            if (!pair.second || !readU32(pair.second + kHashAt, hash) || hash != pair.first)
                return "missing tuning definition";
        }
        for (size_t i = 0; i < count; ++i) {
            uintptr_t record = 0;
            if (!readU64(list + i * sizeof record, record) ||
                record != records.at(now.installed[i]) || !usableFlag(record))
                return "unsupported fitted definition";
        }
        // A linked part can only come from the captured fitted set. Submit it as
        // an already-expanded record. A standalone part keeps normal expansion.
        for (auto hash : remove)
            if (!submit(records.at(hash), hash)) return "removal interrupted";
        for (auto hash : add)
            if (!submit(records.at(hash), 0)) return "fitting interrupted";
        return nullptr;
    }

    // A previous fit may have installed a linked part immediately. Read the
    // current list for each call. Never mark records that have left the car.
    bool markFitted(Marked& changed) const {
        uint32_t count = 0;
        uintptr_t list = 0;
        if (!readU32(shop.component + kCountAt, count) || count > tuning::kMaxInstalled ||
            !readU64(shop.component + kItemsAt, list) || (count && !plausiblePtr(list))) return false;
        for (size_t i = 0; i < count; ++i) {
            uintptr_t record = 0;
            if (!readU64(list + i * sizeof record, record) || !plausiblePtr(record) ||
                !usableFlag(record)) return false;
            changed.enable(record);
        }
        return true;
    }

    bool submit(uintptr_t definition, uint32_t removing) const {
        Marked changed;
        const uint8_t expand = *reinterpret_cast<uint8_t*>(definition + kStandalone);
        if (expand > 1) return false;
        __try {
            if (removing) {
                changed.enable(definition);
                reinterpret_cast<RemoveFn>(shop.base + kRemove.rva)(shop.component, removing, 0);
            } else {
                // A fit can implicitly remove an existing linked part in its slot.
                if (!markFitted(changed)) return false;
                reinterpret_cast<InstallFn>(shop.base + kInstall.rva)(shop.component, definition, 0, expand);
            }
        } __finally {
            changed.reset();
        }
        return true;
    }

    const char* run() const {
        const auto guard = shop.base + kGuard;
        const char* result = nullptr;
        __try {
            reinterpret_cast<LockFn>(shop.base + kEnter.rva)(guard);
            __try {
                result = locked();
            } __finally {
                reinterpret_cast<LockFn>(shop.base + kLeave.rva)(guard);
            }
        } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(); }
        return result;
    }
};

const char* Shop::apply(const tuning::Snapshot& now, const tuning::Hashes& remove,
                        const tuning::Hashes& add) const {
    if (!headMatches(base, kEnter) || !headMatches(base, kLeave) ||
        !headMatches(base, kInstall) || !headMatches(base, kRemove))
        return "unverified tuning restore";
    Records records;
    for (auto hash : now.installed) records.emplace(hash, 0);
    for (auto hash : add) records.emplace(hash, 0);
    if (!catalogueEach([&](uint32_t hash, uintptr_t definition, bool) {
        auto it = records.find(hash);
        if (it == records.end()) return true;
        if (it->second && it->second != definition) return false;
        it->second = definition;
        return true;
    })) return "ambiguous tuning catalogue";
    if (!writable()) return "not controlled";
    const char* error = Refit{*this, now, records, remove, add}.run();
    logf("tuning restore: model=%016llX kit=%08X fitted=%zu remove=%zu add=%zu result=%s",
         static_cast<unsigned long long>(now.model), now.kit, now.installed.size(),
         remove.size(), add.size(), error ? error : "submitted");
    return error;
}
