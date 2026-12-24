// Towing a trailer (V13): tow.h has the node and the rules. Ours: five times a second, whether the truck we drive has a
// trailer on it, shared as one of our vehicles. Theirs: truck and trailer are placed by their poses like any car, told
// not to collide with each other, and a hitch this game made between two copies is undone (it would pull one off its
// place). Included by vimp.cpp. Log: "tow:" lines.
// The natives, as this build's exe has them (each read in it): GET_VEHICLE_TRAILER_VEHICLE (truck, out entity) -> BOOL;
// ATTACH_VEHICLE_TO_TRAILER (truck, trailer, how far to look): nothing when it is no trailer or has one already;
// DETACH_VEHICLE_FROM_TRAILER (truck): lets go of what the truck tows.
#pragma once
#include "tow.h"

namespace towsync {

constexpr uint64_t kTrailerOf = 0x613CF8BE307985DCull, kHook = 0x7423906E9A963923ull, kUnhook = 0xC2AA01AE86445C34ull,
                   kNoHit = 0x7DDC3C721FC840F9ull;  // SET_ENTITY_NO_COLLISION_ENTITY (a, b, this frame)

// truck -> trailer, as the trucks' nodes say (ours too), and that node's version: counted per truck, as CONTROLS, so a
// new driver's is newer than the last one's.
struct Says { uint16_t trailer = 0, version = 0; };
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
        trailer = vh::invoke<BOOL>(kTrailerOf, truck, &out) ? out : Entity{};
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool hook(Vehicle truck, Vehicle trailer, bool on) {
    __try {
        if (on) vh::invoke<void>(kHook, truck, trailer, tow::kHookM);
        else vh::invoke<void>(kUnhook, truck);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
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
    if (PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE)) truck = vh::invoke<Entity>(0xE5D157829F6B52FEull, me, FALSE);  // GET_VEHICLE_PED_IS_USING
    MyVehicle* mt = truck.valid() && pedInSeat(truck, -1) == me ? oursBy(truck) : nullptr;
    if (!mt) return g_driver.left();
    tow::In in;
    in.truck = mt->net;
    Vehicle trailer{};
    if (!trailerOf(truck, trailer)) return fault("GET_VEHICLE_TRAILER_VEHICLE");
    in.tows = trailer.valid() && ENTITY::DOES_ENTITY_EXIST(trailer);
    if (in.tows) {
        if (MyVehicle* t = oursBy(trailer)) {
            in.trailerOurs = true;
            in.trailer = t->net;
        } else {
            for (auto& [net, rm] : g_remotes)
                if (rm.kind == ENTITY_VEHICLE && rm.spawned && net < 0xFF00 && rm.ped == trailer) in.trailer = net;
        }
    }
    if (auto s = g_says.find(in.truck); s != g_says.end()) in.said = s->second.trailer;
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
        if (!hook(truck, vehicleFor(in.said), true)) return fault("ATTACH_VEHICLE_TO_TRAILER");
        if (++g_lines <= 40) logf("tow: trailer %u hooked on our truck %u, as it was", in.said, in.truck);
    }
    if (changes) {
        Says& s = g_says[in.truck];
        s.trailer = say;
        Item it;
        it.kind = ITEM_NODE;
        it.net = in.truck;
        it.node = tow::NODE_TOW;
        it.version = ++s.version;
        it.data = tow::write(say);
        g_relSend.push(it);
        if (++g_lines <= 40) logf(say ? "tow: our truck %u tows trailer %u; sent" : "tow: our truck %u tows nothing now (%u); sent", in.truck, say);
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
        vh::invoke<void>(kNoHit, truck, trailer, TRUE);
        Vehicle on{};
        if (!look || mine) continue;
        if (!trailerOf(truck, on)) return fault("GET_VEHICLE_TRAILER_VEHICLE");
        if (on.valid() && !hook(truck, on, false)) return fault("DETACH_VEHICLE_FROM_TRAILER");
    }
}

// A TOW node on a vehicle. false: not one.
bool onNode(uint16_t truck, uint8_t node, uint16_t version, const std::vector<uint8_t>& d) {
    if (node != tow::NODE_TOW) return false;
    uint16_t trailer = 0;
    if (!tow::read(d, trailer) || trailer == truck) return true;
    Says& s = g_says[truck];
    if (s.trailer != trailer && ++g_lines <= 40) logf(trailer ? "tow: truck %u tows trailer %u" : "tow: truck %u tows nothing now (%u)", truck, trailer);
    s = {trailer, version};
    return true;
}

// After WELCOME: the vehicles' ids are the new server's.
void hello() {
    g_says.clear();
    g_driver = tow::Driver{};
}

}  // namespace towsync
