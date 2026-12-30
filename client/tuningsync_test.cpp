// Run the actual tuning state machine, wire codec and refit planner against a
// simulated game and reliable transport. No SDK, game process or socket needed.
#include "wire.h"
#include "tuning_replica.h"
#include "tuning_pace.h"
#include "gamehost/runtime.h"
#include <cstdio>

using namespace wire;
namespace {
constexpr uint16_t kNet = 17;
constexpr uint64_t kModel = 0xFEDCBA9876543210ull;
const tuning::Equipment factory{kModel, 2, 0, {99, 1}};
const tuning::Equipment tuned{kModel, 2, 0, {99, 3, 0xE0000001u}};
struct Vehicle {
    int id = 0;
    bool valid() const { return id != 0; }
    bool operator==(Vehicle other) const { return id == other.id; }
    bool operator!=(Vehicle other) const { return !(*this == other); }
};
constexpr Vehicle kCar{7};
int g_myId = 1, g_sentVeh = (kNet << 8) | 255;
std::map<uint16_t, int> g_netOwner;
struct Mine { uint16_t net; Vehicle veh; };
struct Remote { int kind; bool left, spawned; Vehicle ped; };
std::map<int, Mine> g_myVehicles;
std::map<uint16_t, Remote> g_remotes;
namespace trafficsync {
struct Traffic { uint16_t net; Vehicle ref; };
struct { std::map<int, Traffic> mine; } g;
}
namespace vsync {
constexpr int kLookComp = 1;
struct Copy {
    Vehicle v;
    bool haveRead = true, partsSettled = true;
    uint8_t toldWindows = 1, toldTyres = 1, smashCheck = 1;
    uint64_t partsAfter = 0;
};
std::map<uint16_t, Copy> g_copies;
}

struct Fixture {
    tuning::Equipment equipment = factory;
    bool pending = false, reject = false, extraOnFirstFit = false;
    std::vector<uint64_t> fits; // when a script's part went to the game
    unsigned reads = 0, queries = 0, writes = 0, plates = 0, dents = 0, hellos = 0;
    uint64_t now = 0;
    std::vector<std::vector<uint8_t>> uploads;
} game;
RelSend g_relSend;
void logf(const char*, ...) {}
void sendBlob(uint8_t kind, const std::vector<uint8_t>& data) {
    if (kind == KIND_HELLO_TUNING && data.empty()) ++game.hellos;
    if (kind == KIND_TUNING) game.uploads.push_back(data);
}
namespace platesync {
void afterPreset(uint16_t net, uint64_t) { if (net == kNet) ++game.plates; }
}
namespace deformationsync {
void invalidate(uint16_t net, uint64_t) { if (net == kNet) ++game.dents; }
}

int kObjectFromRef = 1;
} // namespace

namespace vimp::host {
void* gameBase() { return &game; }
} // namespace vimp::host
namespace vimp::gamehost {
const RuntimeInfo& runtime_info() noexcept {
    static constexpr RuntimeInfo mock{+[]() -> std::uint32_t { return 1794606036u; }};
    return mock;
}
} // namespace vimp::gamehost

namespace {
bool headMatches(uintptr_t, int signature) { return signature != 0; }
uint16_t sharedVehicleNet(Vehicle v, bool& shared) { shared = v == kCar; return shared ? kNet : 0; }

namespace vehicle_shop {
constexpr int kSlots = 1, kOptions = 1, kRead = 1, kFree = 1, kEnter = 1, kLeave = 1, kInstall = 1, kRemove = 1;
bool faulted = false;
struct Shop {
    Vehicle vehicle;
    uint16_t copyNet = 0;
    const char* open() const { return vehicle == kCar ? nullptr : "invalid vehicle"; }
    const char* identity(tuning::Snapshot& out) const {
        out.model = game.equipment.model;
        out.kit = game.equipment.kit;
        out.preset = game.equipment.preset;
        return nullptr;
    }
    const char* waiting(bool& pending) const { pending = game.pending; return nullptr; }
    const char* installed(tuning::Hashes& out) const { ++game.reads; out = game.equipment.installed; return nullptr; }
    const char* list(uint32_t slot, tuning::Hashes& out) const {
        ++game.queries;
        // Factory part 99 is never offered. The linked layer belongs to a second slot.
        if (slot == 0) out = {10, 11};
        else if (slot == 10) out = {1, 3, 4};
        else if (slot == 11) out = {0xE0000001u};
        else return "unknown slot";
        return nullptr;
    }
    const char* unchanged(const tuning::Snapshot& before) const {
        return tuning::sameEquipment(before, game.equipment) ? nullptr : "changed";
    }
    bool writable() const {
        if (copyNet) return copyNet == kNet && g_remotes.count(copyNet) && g_remotes.at(copyNet).ped == vehicle;
        return g_netOwner.at(kNet) == g_myId;
    }
    bool links(tuning::Hashes& linked) const { linked = {0xE0000001u}; return true; }
    const char* read(uint32_t slot, uint32_t& item) const {
        item = 0;
        tuning::Hashes options;
        if (auto error = list(slot, options)) return error;
        for (auto part : game.equipment.installed) if (tuning::contains(options, part)) item = part;
        return nullptr;
    }
    const char* replace(uint32_t old, uint32_t item) const {
        game.fits.push_back(game.now);
        auto& installed = game.equipment.installed;
        installed.erase(std::remove(installed.begin(), installed.end(), old), installed.end());
        if (item) installed.push_back(item);
        return nullptr;
    }
    const char* apply(const tuning::Snapshot&, const tuning::Hashes& remove, const tuning::Hashes& add) const {
        ++game.writes;
        if (game.reject) return nullptr; // Submitted successfully but silently refused by the game.
        auto& installed = game.equipment.installed;
        for (auto part : remove) {
            auto pos = std::find(installed.begin(), installed.end(), part);
            if (pos == installed.end() || part == 99) return "invalid removal";
            installed.erase(pos);
        }
        installed.insert(installed.end(), add.begin(), add.end());
        if (game.extraOnFirstFit && game.writes == 1) installed.push_back(4);
        return nullptr;
    }
};
tuning::Pace<Vehicle> pace;
uint32_t slotOf(uint32_t item) { return (item && item < 5) || item == 77 ? 10 : item == 0xE0000001u ? 11 : 0; }
const char* fit(Vehicle vehicle, const tuning::Change& change) {
    Shop shop{vehicle};
    if (auto error = shop.open()) return error;
    return tuning::change(shop, change.slot, change.item);
}
}
#include "tuningsync.h"
using namespace tuningsync;

void advance(unsigned ms) {
    const uint64_t end = game.now + ms;
    while (game.now < end) step(game.now += 50);
}

void connect(bool owner) {
    game = {};
    vehicle_shop::pace.clear();
    g_myVehicles.clear();
    g_remotes.clear();
    vsync::g_copies.clear();
    g_relSend.pending.clear();
    hello();
    introduce(kNet, true);
    appearance(kNet, kModel);
    g_netOwner[kNet] = owner ? g_myId : 2;
    if (owner) g_myVehicles[1] = {kNet, kCar};
    else {
        g_remotes[kNet] = {ENTITY_VEHICLE, false, true, kCar};
        vsync::g_copies[kNet] = {kCar};
    }
}

void accept() { receive(KIND_HELLO_TUNING, {}); }
void deliver(uint32_t version, const tuning::Equipment& parts, uint16_t epoch = 0) {
    receive(KIND_TUNING, vehicleTuning(kNet, epoch, version, parts));
}
#define CHECK(expr) do { if (!(expr)) { std::printf("line %d: %s\n", __LINE__, #expr); return 1; } } while (0)
} // namespace

int main() {
    // Unsupported images never negotiate. A legacy server cannot trigger reads or writes.
    kObjectFromRef = 0;
    connect(true);
    accept();
    CHECK(!state.active && game.hellos == 0);
    kObjectFromRef = 1;
    connect(true);
    receive(KIND_HELLO_TUNING, {1});
    deliver(1, tuned);
    advance(3000);
    CHECK(game.hellos == 1 && !state.active && !game.reads && game.uploads.empty());

    // A changed first reading and a busy queue both postpone the initial report.
    accept();
    advance(400);
    CHECK(game.reads == 1 && game.uploads.empty());
    game.equipment = tuned;
    advance(150);
    CHECK(game.uploads.empty());
    game.pending = true;
    advance(800);
    CHECK(game.uploads.empty());
    game.pending = false;
    advance(1000);
    CHECK(game.uploads.size() == 1 && game.uploads[0] == vehicleTuning(kNet, 0, 1, tuned));
    game.equipment = factory;
    advance(500);
    CHECK(game.uploads.size() == 1);
    receive(KIND_TUNING, game.uploads.front());
    advance(500);
    CHECK(game.uploads.size() == 2 && game.uploads.back() == vehicleTuning(kNet, 0, 2, factory));
    receive(KIND_TUNING, game.uploads.back());
    std::reverse(game.equipment.installed.begin(), game.equipment.installed.end());
    advance(6000);
    CHECK(game.uploads.size() == 2 && !game.queries && !game.writes);
    game.equipment = tuned;
    leaving(kNet, game.now);
    CHECK(game.uploads.size() == 3 && game.uploads.back() == vehicleTuning(kNet, 0, 3, tuned));
    game.equipment = factory;
    leaving(kNet, game.now);
    leaving(kNet, game.now);
    CHECK(game.uploads.size() == 4 && game.uploads.back() == vehicleTuning(kNet, 0, 4, factory));
    deliver(3, tuned);
    CHECK(!blocked(kNet, game.now) && tuning::sameEquipment(state.cars.at(kNet).sent, factory));
    deliver(4, factory);
    CHECK(!blocked(kNet, game.now) && state.cars.at(kNet).sent.installed.empty());
    game.equipment = tuned;
    leaving(kNet, game.now);
    game.equipment = factory;
    leaving(kNet, game.now);
    deliver(6, factory); // Server coalesced the last two reports.
    CHECK(!blocked(kNet, game.now) && state.cars.at(kNet).sent.installed.empty());
    advance(3000);
    CHECK(game.uploads.size() == 6 && game.writes == 0);

    // Legacy owner: hold back damage briefly, then allow it without a tuning snapshot.
    connect(false);
    accept();
    advance(500);
    CHECK(blocked(kNet, game.now) && !game.reads);
    advance(1500);
    CHECK(!blocked(kNet, game.now));
    auto other = tuned;
    other.model ^= 1;
    deliver(1, other);
    deliver(1, tuned, 1);
    CHECK(!state.received && !game.writes);

    // Reproduce the observed extra linked part. Verify two passes, one final
    // invalidation of the body and no feedback from the receiving client.
    game.extraOnFirstFit = true;
    deliver(1, tuned);
    CHECK(blocked(kNet, game.now) && !game.reads);
    advance(350);
    CHECK(game.writes == 1 && !game.dents && blocked(kNet, game.now));
    advance(2000);
    CHECK(game.writes == 2 && state.applied == 1 && !state.errors && !blocked(kNet, game.now));
    CHECK(game.dents == 1 && game.plates == 1 && game.uploads.empty());
    CHECK(tuning::sameEquipment(game.equipment, tuned));
    const auto& copy = vsync::g_copies.at(kNet);
    CHECK(!copy.haveRead && !copy.partsSettled && !copy.smashCheck && !copy.toldWindows && !copy.toldTyres);
    CHECK(copy.partsAfter > 0);
    deliver(1, factory);
    CHECK(state.received == 1 && equipped(kNet) && !blocked(kNet, game.now));
    vehicle_shop::faulted = true;
    CHECK(!equipped(kNet) && !blocked(kNet, game.now)); // Keep legacy paint and damage available.
    vehicle_shop::faulted = false;

    // A promoted passenger whose local copy drifted must first reapply the confirmed snapshot.
    game.equipment = factory;
    g_netOwner[kNet] = g_myId;
    g_myVehicles[1] = {kNet, kCar};
    g_remotes.clear();
    handover(kNet, 1, game.now);
    deliver(2, factory); // old epoch
    advance(2500);
    CHECK(game.writes == 3 && tuning::sameEquipment(game.equipment, tuned) && game.uploads.empty());
    game.equipment = factory;
    advance(600);
    CHECK(game.uploads.size() == 1 && game.uploads[0] == vehicleTuning(kNet, 1, 2, factory));
    introduce(kNet, false); // GONE clears the revision, queued work and retry.
    deliver(3, tuned, 1);
    advance(10000);
    CHECK(!state.cars.count(kNet) && game.uploads.size() == 1);

    // Applying a late base preset must precede all individual parts.
    connect(false);
    accept();
    auto preset = tuned;
    preset.preset = 123;
    deliver(1, preset);
    advance(2000);
    CHECK(!game.queries && !game.writes && blocked(kNet, game.now));
    game.equipment.preset = preset.preset;
    invalidate(kNet, game.now);
    advance(2000);
    CHECK(state.applied == 1 && tuning::sameEquipment(game.equipment, preset));

    // A part this game's shop does not offer is never fitted, and factory equipment it does not offer is never
    // taken out by us, but neither costs the car the rest of its parts. A corrected revision still completes it.
    connect(false);
    accept();
    auto foreign = tuned;
    foreign.installed.push_back(0xBAD);
    deliver(1, foreign);
    advance(2000);
    CHECK(game.writes == 1 && tuning::sameEquipment(game.equipment, tuned));
    CHECK(state.applied == 1 && !state.errors && !blocked(kNet, game.now) && game.dents == 1);
    CHECK(!equipped(kNet)); // not all of it: the ordinary vehicle state still looks after the paint
    const unsigned asked = game.queries;
    advance(30000);
    CHECK(game.writes == 1 && game.queries == asked && game.dents == 1 && game.uploads.empty()); // settled, no more tries
    game.equipment = factory; // drifted: put right once more
    advance(8000);
    CHECK(game.writes == 2 && tuning::sameEquipment(game.equipment, tuned));
    // Who takes such a car over does not report their own lack of the part, only what changes later.
    g_netOwner[kNet] = g_myId;
    g_myVehicles[1] = {kNet, kCar};
    g_remotes.clear();
    handover(kNet, 1, game.now);
    advance(5000);
    leaving(kNet, game.now);
    CHECK(game.uploads.empty() && !blocked(kNet, game.now));
    game.equipment = factory;
    advance(1000);
    CHECK(game.uploads.size() == 1 && game.uploads[0] == vehicleTuning(kNet, 1, 2, factory));
    receive(KIND_TUNING, game.uploads[0]);
    game.equipment = tuned; // back to what they took over: that is a change too now
    advance(1000);
    CHECK(game.uploads.size() == 2 && game.uploads[1] == vehicleTuning(kNet, 1, 3, tuned));

    connect(false);
    accept();
    foreign.installed = {3};
    deliver(1, foreign);
    advance(2000);
    CHECK(game.writes == 1 && state.applied == 1 && !state.errors);
    CHECK(tuning::sameEquipment(game.equipment, {kModel, 2, 0, {99, 3}}));
    deliver(2, tuned);
    advance(1500);
    CHECK(state.applied == 2 && game.writes == 2 && equipped(kNet) && tuning::sameEquipment(game.equipment, tuned));

    // The part it has stays where the owner's own is not offered: 77 belongs in slot 10, nobody here knows 0xBAD.
    for (const uint32_t missing : {77u, 0xBADu}) {
        connect(false);
        accept();
        foreign.installed = {99, 0xE0000001u, missing};
        deliver(1, foreign);
        advance(3000);
        CHECK(tuning::sameEquipment(game.equipment, {kModel, 2, 0, {99, 1, 0xE0000001u}}));
        CHECK(game.writes == 1 && state.applied == 1 && !state.errors && !equipped(kNet));
    }
    // A slot the owner emptied is emptied, also when a part of another slot is missing.
    connect(false);
    accept();
    game.equipment = tuned;
    foreign.installed = {99, 77};
    deliver(1, foreign);
    advance(3000);
    CHECK(tuning::sameEquipment(game.equipment, {kModel, 2, 0, {99, 3}}));

    // Once it has every part after all, it counts as complete, and losing one again is a change.
    connect(false);
    accept();
    foreign.installed = {99, 3, 0xE0000001u, 0xBAD};
    deliver(1, foreign);
    advance(2000);
    CHECK(!equipped(kNet));
    game.equipment = foreign;
    advance(6000);
    CHECK(equipped(kNet) && game.uploads.empty());
    g_netOwner[kNet] = g_myId;
    g_myVehicles[1] = {kNet, kCar};
    g_remotes.clear();
    handover(kNet, 1, game.now);
    advance(3000);
    CHECK(game.uploads.empty());
    game.equipment = tuned;
    advance(1000);
    CHECK(game.uploads.size() == 1 && game.uploads[0] == vehicleTuning(kNet, 1, 2, tuned));

    // Another kit is still refused as a whole.
    connect(false);
    accept();
    auto kit = tuned;
    kit.kit = 9;
    deliver(1, kit);
    advance(15000);
    CHECK(!game.writes && !state.applied && state.errors == 1 && !equipped(kNet));

    // The game can refuse a valid fit or keep the queue busy. Release damage
    // processing on bounded failure, never spin and never publish a partial state.
    connect(false);
    accept();
    game.reject = true;
    deliver(1, tuned);
    advance(15000);
    CHECK(game.writes == 3 && !state.applied && state.errors == 1 && !blocked(kNet, game.now));
    CHECK(game.uploads.empty() && game.dents == 1);
    game.pending = true;
    deliver(2, tuned);
    advance(15000);
    CHECK(game.writes == 3 && !state.applied && state.errors == 2 && !blocked(kNet, game.now));

    // A script's changes wait for each other, with or without a server that knows tuning: the last one of a slot
    // counts, and a vehicle changes at most every 350 ms.
    connect(true);
    for (uint32_t i = 0; i < 40; ++i) {
        vehicle_shop::pace.put(kCar, {10, 1 + i % 2 * 2}); // 1, 3, 1, 3...
        advance(50);
    }
    CHECK(!game.fits.empty() && game.fits.size() <= 6);
    for (size_t i = 1; i < game.fits.size(); ++i) CHECK(game.fits[i] >= game.fits[i - 1] + 350);
    advance(1000);
    CHECK(tuning::contains(game.equipment.installed, 3) && !vehicle_shop::pace.waiting(kCar));
    // What the game cannot take is given up, and a whole kit replaces what waited.
    game.fits.clear();
    vehicle_shop::pace.put(kCar, {10, 77});
    advance(3000);
    CHECK(vehicle_shop::pace.waiting(kCar));
    advance(1000);
    CHECK(!vehicle_shop::pace.waiting(kCar) && game.fits.empty());
    vehicle_shop::pace.replaced(kCar, game.now);
    CHECK(vehicle_shop::pace.recent(kCar, game.now + 349) && !vehicle_shop::pace.recent(kCar, game.now + 350));

    // A server script's request: the bytes of the server's own test, only for the owner of that epoch.
    uint16_t net = 0, epoch = 0;
    tuning::Hashes emptied, items;
    const std::vector<uint8_t> wireAsk{2, 0, 1, 0, 1, 2, 9, 0, 0, 0, 0xFF, 0xFF, 0xFF, 0xFF, 5, 0, 0, 0};
    CHECK(readTuningAsk(wireAsk, net, epoch, emptied, items) && net == 2 && epoch == 1);
    CHECK(emptied == tuning::Hashes{9} && items == (tuning::Hashes{UINT32_MAX, 5}));
    auto bad = wireAsk;
    bad.pop_back();
    CHECK(!readTuningAsk(bad, net, epoch, emptied, items) && !readTuningAsk({2, 0, 1, 0, 0, 0}, net, epoch, emptied, items));
    const auto ask = [](uint8_t epochNow, uint8_t item) {
        receive(KIND_TUNING_ASK, {kNet, 0, epochNow, 0, 0, 1, item, 0, 0, 0});
    };
    connect(true);
    ask(0, 3);
    advance(2000);
    CHECK(game.fits.empty()); // not negotiated
    accept();
    ask(1, 3);
    advance(2000);
    CHECK(game.fits.empty()); // another epoch
    ask(0, 200);
    ask(0, 3);
    advance(3000);
    CHECK(game.fits.size() == 1 && tuning::contains(game.equipment.installed, 3));
    receive(KIND_TUNING, game.uploads.front()); // the server has what it came with
    advance(1000);
    CHECK(game.uploads.back() != game.uploads.front() && tuning::contains(state.cars.at(kNet).sent.installed, 3)); // and it is reported
    receive(KIND_TUNING_ASK, {kNet, 0, 0, 0, 1, 0, 10, 0, 0, 0}); // empty slot 10
    advance(1000);
    CHECK(game.fits.size() == 2 && !tuning::contains(game.equipment.installed, 3));
    connect(false);
    accept();
    ask(0, 3);
    advance(2000);
    CHECK(game.fits.empty()); // somebody else's car
    std::puts("tuningsync_test: passed");
    return 0;
}
