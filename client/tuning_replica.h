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
    Equipment settled;  // as near to `confirmed` as this vehicle gets here, when parts of it are not offered
    bool applying = false, failed = false;
    unsigned passes = 0;
    static uint32_t successor(uint32_t value) { return value == UINT32_MAX ? 1 : value + 1; }
    uint32_t next() const { return successor(version); }

    // Nothing to fit and nothing new to report.
    bool known(const Equipment& current) const {
        return sameEquipment(current, confirmed) || (!settled.installed.empty() && sameEquipment(current, settled));
    }

    void resetFit() {
        candidate = {};
        settled = {};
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
        settled = {};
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
// `target` is what this vehicle can have of `incoming`: a part that is not offered here is
// left out (what its slot holds stays), and one that is fitted but not offered stays, without
// costing it the rest. `slotOf` tells the slot of a part, 0 for one this game does not know.
template<class Shop, class SlotOf>
const char* reachable(Shop& shop, const Equipment& current, const Equipment& incoming, SlotOf slotOf, Equipment& target) {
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
    target = incoming;
    target.installed.clear();
    Hashes missed, filled;  // the slots of the parts left out, and those that get a part
    for (auto part : incoming.installed) {
        const bool fits = contains(current.installed, part) || std::binary_search(offered.begin(), offered.end(), part);
        if (fits) target.installed.push_back(part);
        else missed.push_back(slotOf(part));
    }
    if (!missed.empty())
        for (auto part : target.installed) filled.push_back(slotOf(part));
    for (auto part : current.installed) {
        if (contains(incoming.installed, part)) continue;
        bool stays = !std::binary_search(offered.begin(), offered.end(), part);
        if (!stays && !missed.empty()) {
            const uint32_t slot = slotOf(part);
            stays = slot && !contains(filled, slot) && (contains(missed, slot) || contains(missed, 0));
        }
        if (stays) target.installed.push_back(part);
    }
    return nullptr;
}
}  // namespace tuning
