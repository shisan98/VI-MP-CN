// The parts scripts change on a vehicle, spaced out: value-only, shared by the live script thread and its test.
//
// Changing the parts of a vehicle every two or three frames closes the game, which still loads the ones before; at one
// batch every 350 ms it held (docs/notes/VEHICLES-KEROSENE.md). So a vehicle's changes go together, kGapMs apart at
// least, and of several changes of one slot in between only the last is made.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace tuning {
struct Change {
    uint32_t slot = 0, item = 0;  // item 0 empties the slot
};

template<class Vehicle>
class Pace {
public:
    static constexpr uint64_t kGapMs = 350, kGiveUpMs = 3000;

    void put(Vehicle vehicle, Change change) {
        Queue& q = of(vehicle);
        q.changes.erase(std::remove_if(q.changes.begin(), q.changes.end(),
            [&](const Change& c) { return c.slot == change.slot; }), q.changes.end());
        q.changes.push_back(change);
        q.failing = 0;
    }

    bool waiting(Vehicle vehicle) const {
        for (const Queue& q : queues)
            if (q.vehicle == vehicle) return !q.changes.empty();
        return false;
    }

    // Whether its parts changed too recently for another batch.
    bool recent(Vehicle vehicle, uint64_t now) const {
        for (const Queue& q : queues)
            if (q.vehicle == vehicle) return q.last && now < q.last + kGapMs;
        return false;
    }

    // A whole kit was fitted: it replaces what waited.
    void replaced(Vehicle vehicle, uint64_t now) {
        Queue& q = of(vehicle);
        q.changes.clear();
        q.last = now;
    }

    void clear() { queues.clear(); }

    // `ready(vehicle)`: nothing else is changing its parts. `fit(vehicle, change)` answers null, or why not: it is
    // tried again for kGiveUpMs and then goes to `dropped(vehicle, change, why)`.
    template<class Ready, class Fit, class Dropped>
    void step(uint64_t now, Ready ready, Fit fit, Dropped dropped) {
        for (Queue& q : queues) {
            if (q.changes.empty() || (q.last && now < q.last + kGapMs) || !ready(q.vehicle)) continue;
            q.last = now;
            const bool late = q.failing && now >= q.failing + kGiveUpMs;
            std::vector<Change> left;
            for (const Change& change : q.changes) {
                const char* why = fit(q.vehicle, change);
                if (!why) continue;
                if (late) dropped(q.vehicle, change, why);
                else left.push_back(change);
            }
            q.changes = std::move(left);
            if (q.changes.empty()) q.failing = 0;
            else if (!q.failing) q.failing = now;
        }
        queues.erase(std::remove_if(queues.begin(), queues.end(), [&](const Queue& q) {
            return q.changes.empty() && now >= q.last + kGapMs;
        }), queues.end());
    }

private:
    struct Queue {
        Vehicle vehicle{};
        std::vector<Change> changes;
        uint64_t last = 0, failing = 0;
    };
    std::vector<Queue> queues;

    Queue& of(Vehicle vehicle) {
        for (Queue& q : queues)
            if (q.vehicle == vehicle) return q;
        queues.emplace_back();
        queues.back().vehicle = vehicle;
        return queues.back();
    }
};
}  // namespace tuning
