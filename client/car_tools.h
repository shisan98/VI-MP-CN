// The game's car tools in our own ped's inventory: with the slim jim the title offers to open a locked door with it, with
// the key cloner to clone the key of a keyless car, each with its own minigame. They are inventory items and no weapons,
// so the inventory's add for weapons refuses them; they go in the way the game books a purchase, without a price.
//
// `book` is adapted from `wallet::addItems` of Kerosene (https://github.com/ACDevkit/Kerosene, `src/wallet.cpp`, commit 0fc654d), MIT,
// Copyright (c) 2026 ACDevkit and Kerosene contributors (from ReSerendipity's pull request #223 there): the addresses,
// the slot list and the order of the calls. Changed: one item, our own inventory lookup and log.
#pragma once

namespace cartools {

constexpr uint32_t kSlimJim = 0xB1A3C751u;    // joaat("tool_slim_jim")
constexpr uint32_t kKeyCloner = 0x80718941u;  // joaat("tool_key_cloner")
inline bool isTool(uint32_t item) { return item == kSlimJim || item == kKeyCloner; }

struct Head { uint32_t rva; uint8_t b[12]; const char* what; };
constexpr Head kReady = {0x00129270, {0x48, 0x89, 0xD0, 0x48, 0x85, 0xD2, 0x74, 0x0A, 0x89, 0xCA, 0x48, 0x89}, "inventory ready"};
constexpr Head kNew = {0x02EC2410, {0x48, 0x83, 0xEC, 0x28, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x27, 0x44}, "new transaction"};
constexpr Head kFind = {0x008F8C70, {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81}, "find slots"};
constexpr Head kMake = {0x02EBA520, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x81, 0xEC, 0x48}, "make change"};
constexpr Head kAdd = {0x015A4F20, {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x18, 0x02, 0x00, 0x00}, "add change"};
constexpr Head kFreeChange = {0x00BFE920, {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48}, "free change"};
constexpr Head kCommit = {0x00DAABA0, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x89, 0xD6, 0x49, 0x8B}, "commit"};
constexpr Head kFree = {0x04D9C130, {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}, "free"};
constexpr uint32_t kNoTransaction = 0x0AB3CD80;  // uint32: the transaction id the game uses for "none"
constexpr uint32_t kNoItemId = 0x0ABB6900;       // 16 bytes: the instance id the game uses for "a new one"
constexpr uint32_t kTxQuery = 0x198, kTxChanges = 0x16C, kSlotSize = 0x38, kReason = 0xBC9403C8u;

struct alignas(16) SlotList {
    uint32_t capacity, count;
    uint8_t* data;
    uint8_t own[4 * kSlotSize];
};
static_assert(offsetof(SlotList, data) == 0x08 && offsetof(SlotList, own) == 0x10, "slot list layout");

inline bool usable() {
    static int state = -1;
    if (state >= 0) return state == 1;
    state = 0;
    if (!wsync::on()) return false;
    for (const Head* h : {&kReady, &kNew, &kFind, &kMake, &kAdd, &kFreeChange, &kCommit, &kFree}) {
        uint8_t now[12] = {};
        if (!readBytes(wsync::g_base + h->rva, now, 12) || std::memcmp(now, h->b, 12) != 0) {
            logf("car tools: off: the %s at +0x%X is not what this build has", h->what, h->rva);
            return false;
        }
    }
    state = 1;
    return true;
}

// 0 booked, 1 inventory not ready, 2 no transaction, 3 nothing committed, 4 it faulted, 5 no slot takes it, 6 no query.
inline int book(uint64_t inv, uint32_t item, uint32_t* offered) {
    using ReadyFn = uint32_t (*)(uint32_t, uint64_t);
    using NewFn = uint64_t (*)(uint64_t, uint32_t, uint8_t, uint32_t);
    using FindFn = uint8_t (*)(uint64_t, uint32_t, int64_t, SlotList*, void*, void*);
    using MakeFn = void (*)(void*, uint32_t, int64_t, const uint8_t*, uint32_t, uint8_t, uint32_t, const uint8_t*, uint64_t, uint8_t);
    using AddFn = void (*)(uint64_t, void*, uint8_t);
    using PtrFn = void (*)(void*);
    using CommitFn = void (*)(uint64_t, uint32_t*, uint64_t*);
    using DeleteFn = void (*)(uint64_t, uint32_t);
    const uintptr_t base = wsync::g_base;
    *offered = 0;
    __try {
        const uint32_t id = *reinterpret_cast<const uint32_t*>(inv + 0x0C);
        const uint64_t storage = *reinterpret_cast<const uint64_t*>(inv + 0x10);
        const uint64_t query = *reinterpret_cast<const uint64_t*>(inv + kTxQuery);
        if (!query) return 6;
        if (!reinterpret_cast<ReadyFn>(base + kReady.rva)(id, storage)) return 1;
        const uint32_t none = *reinterpret_cast<const uint32_t*>(base + kNoTransaction);
        uint32_t transaction = none;
        SlotList slots;
        slots.capacity = 4;
        slots.count = 0;
        slots.data = slots.own;
        const bool found = reinterpret_cast<FindFn>(base + kFind.rva)(query, item, 1, &slots, nullptr, nullptr) != 0;
        *offered = slots.count;
        alignas(16) uint8_t slot[kSlotSize] = {};
        uint32_t slotId = 0;
        for (uint32_t k = 0; found && slots.data && k < slots.count && k < 8; ++k) {
            const uint8_t* s = slots.data + k * kSlotSize;
            const uint32_t sid = *reinterpret_cast<const uint32_t*>(s + 0x30);
            if (!sid || !*reinterpret_cast<const uint64_t*>(s) || !*reinterpret_cast<const uint64_t*>(s + 8)) continue;
            std::memcpy(slot, s, kSlotSize);
            slotId = sid;
            break;
        }
        if (slots.data && slots.data != slots.own) reinterpret_cast<PtrFn>(base + kFree.rva)(slots.data);
        if (!slotId) return 5;
        uint64_t tx = reinterpret_cast<NewFn>(base + kNew.rva)(query, kReason, 0, 0);
        if (!tx) return 2;
        alignas(16) uint8_t change[0x200] = {};
        alignas(16) uint8_t fresh[16];
        std::memcpy(fresh, reinterpret_cast<const void*>(base + kNoItemId), 16);
        reinterpret_cast<MakeFn>(base + kMake.rva)(change, item, 1, slot, slotId, 0, kReason, fresh, 0, 1);
        reinterpret_cast<AddFn>(base + kAdd.rva)(tx, change, 0);
        reinterpret_cast<PtrFn>(base + kFreeChange.rva)(change);
        if (*reinterpret_cast<const uint32_t*>(tx + kTxChanges))
            reinterpret_cast<CommitFn>(base + kCommit.rva)(query, &transaction, &tx);
        else
            (*reinterpret_cast<DeleteFn**>(tx))[3](tx, 1);
        return transaction != none ? 0 : 3;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 4;
    }
}

// Our own ped gets one of the tool: 1 booked, 0 refused.
inline int give(const Ped& me, uint32_t item) {
    const uint64_t inv = wsync::inventoryOf(pedId(me));
    if (!inv || !usable()) {
        logf("car tools: 0x%08X: %s", item, inv ? "off" : "no inventory");
        return 0;
    }
    static const char* const kWhy[] = {"booked", "inventory not ready", "no transaction", "nothing committed", "faulted", "no slot takes it", "no query"};
    uint32_t offered = 0;
    const int r = book(inv, item, &offered);
    logf("car tools: 0x%08X: %s (%u slots offered)", item, kWhy[r], offered);
    return r == 0;
}

}  // namespace cartools
