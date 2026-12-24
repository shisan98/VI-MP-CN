// Value-only client state shared by the live script thread and standalone tests.
#pragma once
#include "vehicle_tuning.h"

namespace tuning {
inline bool sameEquipment(const Equipment& a, const Equipment& b) {
    if (a.model != b.model || a.kit != b.kit || a.preset != b.preset ||
        a.installed.size() != b.installed.size()) return false;
    if (a.installed == b.installed) return true;
    Hashes left = a.installed, right = b.installed;
    std::sort(left.begin(), left.end());
    std::sort(right.begin(), right.end());
    return left == right;
}

// The protocol preserves installation order. Only membership matters for comparison.
// A server echo acknowledges our submission. It must not revert a newer local edit.
struct Replica {
    uint16_t epoch = 0;
    uint32_t version = 0;
    uint64_t model = 0;
    Equipment confirmed, sent, candidate, onExit;
    bool applying = false, failed = false;
    unsigned passes = 0;
    static uint32_t successor(uint32_t value) { return value == UINT32_MAX ? 1 : value + 1; }
    uint32_t next() const { return successor(version); }

    void resetFit() {
        candidate = {};
        passes = 0;
        applying = version != 0;
        failed = false;
    }

    void handover(uint16_t nextEpoch) {
        epoch = nextEpoch;
        sent = {};
        onExit = {};
        resetFit();
    }

    bool receive(uint16_t incomingEpoch, uint32_t revision, Equipment incoming, bool owner) {
        if (epoch != incomingEpoch || !revision || (model && model != incoming.model) ||
            (version && static_cast<int32_t>(revision - version) <= 0)) return false;
        const bool echo = owner && next() == revision && sameEquipment(sent, incoming);
        // The server can coalesce the two reports into one echo of the exit revision.
        const bool last = owner && successor(next()) == revision && sameEquipment(onExit, incoming);
        model = incoming.model;
        version = revision;
        confirmed = std::move(incoming);
        sent = echo ? std::move(onExit) : Equipment{};
        onExit = {};
        if (!echo && !last) resetFit();
        return true;
    }

    bool stable(const Equipment& sample) {
        if (sameEquipment(candidate, sample)) return true;
        candidate = sample;
        return false;
    }
};

// A peer may supply part IDs, never definitions. Only authorize changes in the
// local vehicle's live shop. Keep factory records outside its catalogue in place.
// Linked layers are offered by the kit even if they cannot be fitted individually.
template<class Shop>
const char* compatible(Shop& shop, const Equipment& current, const Equipment& incoming) {
    if (incoming.model != current.model || incoming.kit != current.kit ||
        incoming.preset != current.preset) return "different vehicle configuration";
    Hashes slots, offered;
    if (auto error = shop.list(0, slots)) return error;
    if (slots.empty() || slots.size() > kMaxSlots) return "invalid tuning slots";
    for (auto slot : slots) {
        if (!slot) return "invalid tuning slot";
        Hashes options;
        if (auto error = shop.list(slot, options)) return error;
        if (options.size() > kMaxItems - offered.size()) return "too many tuning options";
        offered.insert(offered.end(), options.begin(), options.end());
    }
    std::sort(offered.begin(), offered.end());
    for (auto part : incoming.installed)
        if (!contains(current.installed, part) && !std::binary_search(offered.begin(), offered.end(), part))
            return "part outside vehicle kit";
    for (auto part : current.installed)
        if (!contains(incoming.installed, part) && !std::binary_search(offered.begin(), offered.end(), part))
            return "missing factory equipment";
    return nullptr;
}
}  // namespace tuning
