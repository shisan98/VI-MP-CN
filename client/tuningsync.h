// Session-local tuning. Only the script thread reads the vehicle or fits a part.
// Network callbacks update value state. They never touch a game definition.
#pragma once
namespace tuningsync {
struct Car : tuning::Replica {
    Vehicle vehicle{};
    uint64_t seen = 0, nextRead = 0, retryAt = 0, firstSeen = 0, deadline = 0, audit = 0;
    bool touched = false;
    // A server script's request (KIND_TUNING_ASK) that is not in the queue yet: slots to empty, then items.
    tuning::Hashes emptied, items;
    bool asked = false;  // report this car's parts, traffic too
};

struct State {
    bool requested = false, active = false;
    std::map<uint16_t, Car> cars;
    uint64_t nextStep = 0, nextSend = 0, report = 0;
    uint16_t cursor = 0;
    unsigned sent = 0, received = 0, applied = 0, errors = 0;
};
State state;

bool ours(uint16_t net) {
    auto owner = g_netOwner.find(net);
    return g_myId > 0 && owner != g_netOwner.end() && owner->second == g_myId;
}

void reset() { state = {}; }

void hello() {
    reset();
    auto base = reinterpret_cast<uintptr_t>(vimp::host::gameBase());
    using namespace vehicle_shop;
    if (!base || ::vimp::gamehost::runtime_info().game_build_stamp() != 1794606036u || faulted ||
        !headMatches(base, kObjectFromRef) || !headMatches(base, vsync::kLookComp) ||
        !headMatches(base, kSlots) || !headMatches(base, kOptions) || !headMatches(base, kRead) ||
        !headMatches(base, kFree) || !headMatches(base, kEnter) || !headMatches(base, kLeave) ||
        !headMatches(base, kInstall) || !headMatches(base, kRemove)) return;
    state.requested = true;
    sendBlob(KIND_HELLO_TUNING, {});
}

void introduce(uint16_t net, bool vehicle) {
    state.cars.erase(net);
    if (state.requested && vehicle && net) state.cars.try_emplace(net);
}

void appearance(uint16_t net, uint64_t model) {
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    Car& c = it->second;
    if (c.model && c.model != model) {
        const auto epoch = c.epoch;
        c = {};
        c.epoch = epoch;
    }
    c.model = model;
}

void handover(uint16_t net, uint16_t epoch, uint64_t now) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || it->second.epoch == epoch) return;
    Car& c = it->second;
    c.handover(epoch);
    c.retryAt = c.deadline = 0;
    // The server asks the new owner itself.
    c.emptied.clear();
    c.items.clear();
    // Allow time for the reliable baseline before sampling a promoted copy.
    c.nextRead = now + (c.version ? 100 : 900);
}

void invalidate(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || !it->second.version) return;
    Car& c = it->second;
    c.resetFit();
    c.nextRead = now + 500;
    c.deadline = 0;
}

bool equipped(uint16_t net) {
    auto it = state.cars.find(net);
    return state.active && !vehicle_shop::faulted && it != state.cars.end() &&
           it->second.version && !it->second.failed && it->second.settled.installed.empty();
}

bool blocked(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (!state.active || it == state.cars.end() || vehicle_shop::faulted) return false;
    const Car& c = it->second;
    if (c.applying) return true;
    // A copy may enter scope just before its reliable equipment. Do not indefinitely
    // stall damage on a vehicle whose owner never negotiated tuning.
    return !ours(net) && !c.version && (!c.firstSeen || now < c.firstSeen + 1400);
}

void receive(uint8_t kind, const std::vector<uint8_t>& body) {
    if (kind == KIND_HELLO_TUNING) {
        if (state.requested && body.empty() && !state.active) {
            state.active = true;
            logf("tuning: negotiated vehicle equipment");
        }
        return;
    }
    if (!state.active) return;
    if (kind == KIND_TUNING_ASK) {
        uint16_t net, epoch;
        tuning::Hashes emptied, items;
        if (!readTuningAsk(body, net, epoch, emptied, items)) {
            ++state.errors;
            return;
        }
        auto it = state.cars.find(net);
        if (it == state.cars.end() || it->second.epoch != epoch || !ours(net)) return;
        Car& c = it->second;
        c.emptied.insert(c.emptied.end(), emptied.begin(), emptied.end());
        c.items.insert(c.items.end(), items.begin(), items.end());
        c.asked = true;
        return;
    }
    if (kind != KIND_TUNING) return;
    uint16_t net, epoch;
    uint32_t version;
    tuning::Equipment incoming;
    if (!readVehicleTuning(body, net, epoch, version, incoming)) {
        ++state.errors;
        return;
    }
    auto it = state.cars.find(net);
    if (it == state.cars.end()) return;
    Car& c = it->second;
    if (!c.receive(epoch, version, std::move(incoming), ours(net))) return;
    ++state.received;
    if (c.sent.installed.empty()) c.retryAt = 0;
    if (c.applying) {
        c.deadline = 0;
        c.nextRead = 0;
    }
}

// Owners read just the fitted list. Enumerating all slot options is reserved for
// the preflight of an actual difference on a receiver, never the polling path.
const char* measure(vehicle_shop::Shop& shop, tuning::Snapshot& out) {
    if (auto error = shop.open()) return error;
    if (auto error = shop.identity(out)) return error;
    if (auto error = shop.waiting(out.pending)) return error;
    if (out.pending) return "tuning pending";
    if (auto error = shop.installed(out.installed)) return error;
    return tuning::validate(out);
}

void publish(uint16_t net, Car& c, uint64_t now) {
    if (c.sent.installed.empty() || !ours(net) || c.applying || c.failed ||
        now < c.retryAt || g_relSend.pending.size() >= 128) return;
    auto body = vehicleTuning(net, c.epoch, c.next(), c.sent);
    if (body.empty()) return;
    sendBlob(KIND_TUNING, body);
    c.retryAt = now + (c.retryAt ? 8000 : 2000);
    state.nextSend = now + 150;
    state.cursor = net;
    ++state.sent;
}

void leaving(uint16_t net, uint64_t now) {
    auto it = state.cars.find(net);
    if (!state.active || !ours(net) || it == state.cars.end()) return;
    Car& c = it->second;
    if (!c.vehicle.valid() || c.applying || c.failed) return;
    vehicle_shop::Shop shop{c.vehicle};
    tuning::Snapshot current;
    if (measure(shop, current) || (c.model && c.model != current.model)) return;
    if (c.retryAt && !c.sent.installed.empty()) {
        // REL preserves order. Put at most one newer state behind the outstanding
        // submission and ahead of the seat release, even if the first echo is late.
        if (!c.onExit.installed.empty() || tuning::sameEquipment(current, c.sent) ||
            g_relSend.pending.size() >= 128) return;
        c.onExit = std::move(current);
        sendBlob(KIND_TUNING, vehicleTuning(net, c.epoch, Car::successor(c.next()), c.onExit));
        ++state.sent;
        c.retryAt = now + 2000;
        return;
    }
    c.sent = c.known(current) ? tuning::Equipment{} : std::move(current);
    publish(net, c, now);
}

void finish(uint16_t net, Car& c, uint64_t now, const char* error) {
    c.applying = false;
    c.failed = error != nullptr;
    c.candidate = {};
    c.nextRead = now + 400;
    c.audit = now + 5000;
    if (error) {
        ++state.errors;
        logf("tuning: vehicle %u revision %u skipped: %s", net, c.version, error);
    } else {
        ++state.applied;
        logf("tuning: vehicle %u revision %u verified, %zu items after %u passes%s", net, c.version,
             (c.settled.installed.empty() ? c.confirmed : c.settled).installed.size(), c.passes,
             c.settled.installed.empty() ? "" : ", but for parts its shop does not offer here");
    }
    // A refit can rebuild the body. Invalidate once at the end, even after a
    // partially applied batch, so geometry and broken parts can settle in order.
    if (c.touched) {
        platesync::afterPreset(net, now);
        deformationsync::invalidate(net, now);
        auto it = vsync::g_copies.find(net);
        if (it != vsync::g_copies.end() && it->second.v == c.vehicle) {
            auto& copy = it->second;
            copy.haveRead = copy.partsSettled = false;
            copy.toldWindows = copy.toldTyres = copy.smashCheck = 0;
            copy.partsAfter = now + 500;
        }
        c.touched = false;
    }
}

void check(uint16_t net, Car& c, bool local, uint64_t now, bool& fitBudget) {
    vehicle_shop::Shop shop{c.vehicle};
    tuning::Snapshot current;
    if (c.applying && !c.deadline) c.deadline = now + 9000;
    if (const char* error = measure(shop, current)) {
        c.candidate = {};
        c.nextRead = now + (c.applying ? 200 : 750);
        if (c.applying && now >= c.deadline) finish(net, c, now, error);
        return;
    }
    if (c.model && c.model != current.model) {
        if (c.applying) finish(net, c, now, "vehicle model mismatch");
        c.nextRead = now + 2000;
        return;
    }
    c.model = current.model;
    if (tuning::sameEquipment(current, c.confirmed)) c.settled = {};
    if (!c.applying && local) {
        const bool driving = g_sentVeh > 0 && (g_sentVeh >> 8) == net;
        c.nextRead = now + (driving ? 175 : 1200);
        if (!c.stable(current)) {
            c.nextRead = now + 150;
            return;
        }
        if (c.sent.installed.empty() && !c.known(current))
            c.sent = std::move(current);
        return;
    }
    if (!c.applying) {
        c.audit = now + 5000;
        if (c.known(current)) return;
        c.resetFit();
        c.deadline = now + 9000;
    }
    c.nextRead = now + 175;
    if (now >= c.deadline) return finish(net, c, now, "refit timed out");
    if (current.kit != c.confirmed.kit || current.preset != c.confirmed.preset) {
        // The ordinary vehicle state applies the base preset first.
        c.candidate = {};
        return;
    }
    if (!c.stable(current)) return;
    if (tuning::sameEquipment(current, c.confirmed)) return finish(net, c, now, nullptr);
    if (!fitBudget) return;
    fitBudget = false;
    tuning::Equipment target;
    if (auto error = tuning::reachable(shop, current, c.confirmed, vehicle_shop::slotOf, target)) return finish(net, c, now, error);
    if (tuning::sameEquipment(current, target)) {
        c.settled = std::move(target);
        return finish(net, c, now, nullptr);
    }
    if (c.passes >= 3) return finish(net, c, now, "equipment still differs");
    if (shop.unchanged(current)) {
        c.candidate = {};
        return;
    }
    if (!local) shop.copyNet = net;
    c.touched = true;
    if (auto error = tuning::restore(shop, target)) {
        if (!std::strcmp(error, "tuning pending")) { c.candidate = {}; return; }
        return finish(net, c, now, error);
    }
    ++c.passes;
    c.candidate = {};
    c.nextRead = now + 500;
}

// What a server script asked for goes the way of a local script's changes.
void queueAsked(uint16_t net, Car& c) {
    for (auto slot : c.emptied) vehicle_shop::pace.put(c.vehicle, {slot, 0});
    for (auto item : c.items) {
        if (const uint32_t slot = vehicle_shop::slotOf(item)) vehicle_shop::pace.put(c.vehicle, {slot, item});
        else logf("tuning: vehicle %u: the server asked for %08X, not an item of this game", net, item);
    }
    c.emptied.clear();
    c.items.clear();
}

void flush(uint64_t now) {
    if (vehicle_shop::faulted) return vehicle_shop::pace.clear();
    vehicle_shop::pace.step(now, [&](Vehicle vehicle) {
        bool shared = false;
        const uint16_t net = sharedVehicleNet(vehicle, shared);
        return !net || !blocked(net, now);
    }, vehicle_shop::fit, [](Vehicle, const tuning::Change& change, const char* why) {
        logf("tuning: item %08X not fitted in slot %08X: %s", change.item, change.slot, why);
    });
}

void visit(uint16_t net, Vehicle vehicle, bool local, uint64_t now, unsigned& budget, bool& fitBudget) {
    auto it = state.cars.find(net);
    if (it == state.cars.end() || !vehicle.valid()) return;
    Car& c = it->second;
    c.seen = now;
    if (vehicle != c.vehicle) {
        c.vehicle = vehicle;
        c.resetFit();
        c.firstSeen = now;
        c.nextRead = std::max(c.nextRead, now + 350);
        c.deadline = 0;
        c.touched = false;
    }
    if (local && ours(net) && (!c.emptied.empty() || !c.items.empty())) queueAsked(net, c);
    if (!budget || now < c.nextRead || c.failed || local != ours(net)) return;
    if (!local && !c.applying && (!c.version || now < c.audit)) return;
    --budget;
    check(net, c, local, now, fitBudget);
}

void step(uint64_t now) {
    flush(now);
    if (!state.active || now < state.nextStep || vehicle_shop::faulted) return;
    state.nextStep = now + 50;
    unsigned budget = 6;
    bool fitBudget = true;
    for (const auto& [_, mv] : g_myVehicles) visit(mv.net, mv.veh, true, now, budget, fitBudget);
    for (const auto& [_, car] : trafficsync::g.mine) {
        // Ambient traffic remains on the existing path until promoted or previously tuned.
        auto it = state.cars.find(car.net);
        if (it != state.cars.end() && (it->second.version || it->second.asked))
            visit(car.net, car.ref, true, now, budget, fitBudget);
    }
    for (const auto& [net, rm] : g_remotes)
        if (rm.kind == ENTITY_VEHICLE && !rm.left && rm.spawned && net < 0xFF00)
            visit(net, rm.ped, false, now, budget, fitBudget);
    for (auto it = state.cars.begin(); it != state.cars.end();) {
        // Keep declarations while their model streams, including owner CLAIM replies.
        if (it->second.seen && it->second.seen != now && !g_remotes.count(it->first))
            it = state.cars.erase(it);
        else ++it;
    }
    if (now >= state.nextSend) {
        auto it = state.cars.upper_bound(state.cursor);
        for (size_t i = 0; i < state.cars.size(); ++i, ++it) {
            if (it == state.cars.end()) it = state.cars.begin();
            if (it->second.sent.installed.empty() || now < it->second.retryAt || !ours(it->first)) continue;
            publish(it->first, it->second, now);
            break;
        }
    }
    if (now >= state.report) {
        logf("tuning: %zu tracked, sent %u, received %u, applied %u, errors %u", state.cars.size(),
             state.sent, state.received, state.applied, state.errors);
        state.report = now + 60000;
    }
}
}  // namespace tuningsync
