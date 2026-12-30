// Towing a trailer or a car on a tow truck's hook (V13): tow.h has the node and the rules. Ours: five times a second, whether the truck we drive has a
// trailer on it, shared as one of our vehicles. Theirs: truck and trailer are placed by their poses like any car, told
// not to collide with each other, and a hitch this game made between two copies is undone (it would pull one off its
// place). Included by vimp.cpp. Log: "tow:" lines.
// The natives, as this build's exe has them (each read in it): GET_VEHICLE_TRAILER_VEHICLE (truck, out entity) -> BOOL;
// ATTACH_VEHICLE_TO_TRAILER (truck, trailer, how far to look): nothing when it is no trailer or has one already;
// DETACH_VEHICLE_FROM_TRAILER (truck): lets go of what the truck tows.
// A tow truck's, read in the exe the same way, not yet seen in the game: GET_ENTITY_ATTACHED_TO_TOW_TRUCK (vehicle) ->
// entity, null for anything with nothing on a hook (what a helicopter carries on its rope comes out of it too);
// DETACH_VEHICLE_FROM_TOW_TRUCK (truck, vehicle); SET_VEHICLE_TOW_TRUCK_ARM_POSITION (truck, 0 to 1), nothing on another
// vehicle. 0x0E6ECF1C245613A7 is in the lists as AttachVehicleToCargobob, but it refuses helicopters and puts the
// vehicle on a tow truck's hook. It must never be called with a truck that has no hook (it does not look): kHookPart
// (truck, 0) gives the hook's object, null when there is none, and is asked first.
#pragma once
#include "tow.h"

namespace towsync {

constexpr uint64_t kTrailerOf = 0x613CF8BE307985DCull, kHook = 0x7423906E9A963923ull, kUnhook = 0xC2AA01AE86445C34ull,
                   kNoHit = 0x7DDC3C721FC840F9ull;  // SET_ENTITY_NO_COLLISION_ENTITY (a, b, this frame)
constexpr uint64_t kOnHook = 0xC0A55E5736330E13ull, kOffHook = 0x52217E13FD005437ull, kArm = 0x175210AED6D16017ull,
                   kPutOnHook = 0x0E6ECF1C245613A7ull, kHookPart = 0xFE34BDA9FCF6B6B6ull;
constexpr float kArmUp = 1.0f;

// truck -> trailer, as the trucks' nodes say (ours too), and that node's version: counted per truck, as CONTROLS, so a
// new driver's is newer than the last one's.
struct Says { uint16_t trailer = 0, version = 0; uint8_t how = tow::kTrailerHitch; };
std::map<uint16_t, Says> g_says;
tow::Driver g_driver;
uint64_t g_nextAt = 0;
bool g_broken = false;
int g_lines = 0;

void fault(const char* what) {
    if (!g_broken) logf("tow: %s faulted (guarded): trailers are not shared", what);
    g_broken = true;
}
bool trailerOf(Vehicle truck, Vehicle& trailer) {
    __try {
        Entity out{};
        trailer = gta::invoke<BOOL>(kTrailerOf, truck, &out) ? out : Entity{};
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// The vehicle on a tow truck's hook; none: an invalid one.
bool onHook(Vehicle truck, Vehicle& car) {
    __try {
        car = gta::invoke<Entity>(kOnHook, truck);
        if (car.valid() && (!ENTITY::DOES_ENTITY_EXIST(car) || !gta::invoke<BOOL>(0xA03313B33C26950Bull, car))) car = Entity{};  // IS_ENTITY_A_VEHICLE
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// What the truck has on it, and how it holds it.
bool towedBy(Vehicle truck, Vehicle& what, uint8_t& how) {
    how = tow::kTrailerHitch;
    if (!trailerOf(truck, what)) return fault("GET_VEHICLE_TRAILER_VEHICLE"), false;
    if (what.valid() && ENTITY::DOES_ENTITY_EXIST(what)) return true;
    how = tow::kTowHook;
    if (!onHook(truck, what)) return fault("GET_ENTITY_ATTACHED_TO_TOW_TRUCK"), false;
    return true;
}
bool hook(Vehicle truck, Vehicle trailer, uint8_t how) {
    __try {
        if (how != tow::kTowHook) gta::invoke<void>(kHook, truck, trailer, tow::kHookM);
        else if (gta::invoke<Entity>(kHookPart, truck, 0).valid()) gta::invoke<void>(kPutOnHook, truck, trailer);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(how == tow::kTowHook ? "hooking a car on a tow truck" : "ATTACH_VEHICLE_TO_TRAILER"), false; }
}
bool unhook(Vehicle truck, Vehicle trailer, uint8_t how) {
    __try {
        if (how == tow::kTowHook) gta::invoke<void>(kOffHook, truck, trailer);
        else gta::invoke<void>(kUnhook, truck);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault(how == tow::kTowHook ? "DETACH_VEHICLE_FROM_TOW_TRUCK" : "DETACH_VEHICLE_FROM_TRAILER"), false; }
}
bool armUp(Vehicle truck) {
    __try {
        gta::invoke<void>(kArm, truck, kArmUp);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return fault("SET_VEHICLE_TOW_TRUCK_ARM_POSITION"), false; }
}
// Another player is at the wheel of `net`.
bool playerDrives(uint16_t net) {
    for (auto& [_, p] : g_remotes)
        if (p.kind == ENTITY_PLAYER && !p.left && p.vehNet == net && p.seat < 0) return true;
    return false;
}
// A copy that hangs on a tow truck's hook: its nose is up at a standstill too, so driveVehicle holds it at its pose and
// leaves nothing to its wheels.
bool hangs(uint16_t net) {
    for (auto& [truck, s] : g_says)
        if (net && s.trailer == net && s.how == tow::kTowHook) return true;
    return false;
}
MyVehicle* oursBy(Vehicle v) {
    for (auto& [l, mv] : g_myVehicles)
        if (mv.veh == v) return &mv;
    return nullptr;
}
bool oursByNet(uint16_t net) {
    for (auto& [l, mv] : g_myVehicles)
        if (mv.net == net) return true;
    return false;
}
void ask(uint16_t net) {
    if (g_srvPushes) sendBlob(60, {static_cast<uint8_t>(net & 0xFF), static_cast<uint8_t>(net >> 8)});  // KIND_PUSH
}

// The truck we drive.
void ours(Ped me, uint64_t now) {
    Vehicle truck{};
    if (pedread::read(me, pedread::State::in_any_vehicle)) truck = gta::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE);  // GET_VEHICLE_PED_IS_USING
    MyVehicle* mt = truck.valid() && pedInSeat(truck, -1) == me ? oursBy(truck) : nullptr;
    if (!mt) return g_driver.left();
    tow::In in;
    in.truck = mt->net;
    Vehicle trailer{};
    uint8_t how = tow::kTrailerHitch, saidHow = tow::kTrailerHitch;
    if (!towedBy(truck, trailer, how)) return;
    in.tows = trailer.valid();
    if (in.tows) {
        if (MyVehicle* t = oursBy(trailer)) {
            in.trailerOurs = true;
            in.trailer = t->net;
        } else {
            for (auto& [net, rm] : g_remotes)
                if (rm.kind == ENTITY_VEHICLE && rm.spawned && net < 0xFF00 && rm.ped == trailer) in.trailer = net;
            in.driven = in.trailer && playerDrives(in.trailer);
        }
    }
    if (auto s = g_says.find(in.truck); s != g_says.end()) in.said = s->second.trailer, saidHow = s->second.how;
    if (in.said) {
        in.saidOurs = oursByNet(in.said);
        in.saidHere = in.saidOurs || vehicleFor(in.said).valid();
    }
    bool changes = false;
    uint16_t say = 0;
    const tow::Do what = g_driver.step(in, now, changes, say);
    if (what == tow::Do::Share) {
        const uint16_t local = shareVehicle(trailer, now, true);
        logf("tow: the trailer on our truck %u is our vehicle %u", in.truck, local);
    } else if (what == tow::Do::Ask) {
        const uint16_t net = in.tows ? in.trailer : in.said;
        ask(net);
        if (++g_lines <= 40) logf("tow: trailer %u goes with our truck %u: asked for", net, in.truck);
    } else if (what == tow::Do::Hook) {
        if (!hook(truck, vehicleFor(in.said), saidHow)) return;
        if (++g_lines <= 40) logf("tow: trailer %u hooked on our truck %u, as it was", in.said, in.truck);
    } else if (what == tow::Do::LetGo) {
        if (!unhook(truck, trailer, how)) return;
        if (++g_lines <= 40) logf("tow: vehicle %u has a player at its wheel: our truck %u lets go of it", in.trailer, in.truck);
    }
    if (changes) {
        Says& s = g_says[in.truck];
        s.trailer = say;
        s.how = say ? how : tow::kTrailerHitch;
        Item it;
        it.kind = ITEM_NODE;
        it.net = in.truck;
        it.node = tow::NODE_TOW;
        it.version = ++s.version;
        it.data = tow::write(say, say ? how : tow::kTrailerHitch);
        g_relSend.push(it);
        if (++g_lines <= 40) logf(!say ? "tow: our truck %u tows nothing now (%u); sent" : how == tow::kTowHook ? "tow: our truck %u has vehicle %u on its hook; sent" : "tow: our truck %u tows trailer %u; sent", in.truck, say);
    }
}

// Each frame; it looks 5 times a second, but two that go together are told every frame not to collide.
void step(Ped me, uint64_t now) {
    if (g_broken || g_myId < 0) return;
    const bool look = now >= g_nextAt;
    if (look) {
        g_nextAt = now + 200;
        ours(me, now);
        if (g_broken) return;
    }
    for (auto it = g_says.begin(); it != g_says.end();) {
        const uint16_t truckNet = it->first, trailerNet = it->second.trailer;
        const uint8_t saidHow = it->second.how;
        const bool mine = oursByNet(truckNet);
        auto r = g_remotes.find(truckNet);
        if (!mine && (r == g_remotes.end() || r->second.left)) {
            it = g_says.erase(it);
            continue;
        }
        ++it;
        if (!trailerNet) continue;
        const Vehicle truck = vehicleFor(truckNet), trailer = vehicleFor(trailerNet);
        if (!truck.valid() || !trailer.valid() || !ENTITY::DOES_ENTITY_EXIST(truck) || !ENTITY::DOES_ENTITY_EXIST(trailer)) continue;
        if (mine && oursByNet(trailerNet)) continue;  // both ours: the game's own hitch
        gta::invoke<void>(kNoHit, truck, trailer, TRUE);
        Vehicle on{};
        if (!look || mine) continue;
        uint8_t how = tow::kTrailerHitch;
        if (saidHow == tow::kTowHook && !armUp(truck)) return;
        if (!towedBy(truck, on, how)) return;
        if (on.valid() && !unhook(truck, on, how)) return;
    }
}

// A TOW node on a vehicle. false: not one.
bool onNode(uint16_t truck, uint8_t node, uint16_t version, const std::vector<uint8_t>& d) {
    if (node != tow::NODE_TOW) return false;
    uint16_t trailer = 0;
    uint8_t how = tow::kTrailerHitch;
    if (!tow::read(d, trailer, how) || trailer == truck) return true;
    Says& s = g_says[truck];
    if (s.trailer != trailer && ++g_lines <= 40) logf(!trailer ? "tow: truck %u tows nothing now (%u)" : how == tow::kTowHook ? "tow: truck %u has vehicle %u on its hook" : "tow: truck %u tows trailer %u", truck, trailer);
    s = {trailer, version, how};
    return true;
}

// After WELCOME: the vehicles' ids are the new server's.
void hello() {
    g_says.clear();
    g_driver = tow::Driver{};
}

}  // namespace towsync
