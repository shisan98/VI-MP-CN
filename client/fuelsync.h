// The petrol in shared vehicles (D18): fuel.h has the node and the rules. Included by vimp.cpp. Log: "fuel:" lines.
// The natives, as this build's exe has them (read in it, and checked in the game for the fuel functions of scripts):
// GET_VEHICLE_PETROL_CAPACITY_AND_LEVEL (vehicle, out litres it holds, out litres in it), which leaves both alone or gives
// 0 for one with no tank; SET_PETROL_LEVEL_FRACTION (vehicle, 0..1), nothing outside that.
#pragma once
#include "fuel.h"

namespace fuelsync {

constexpr uint64_t kGet = 0x9D3825FF88C2ACF0ull, kSet = 0x27AF2B2CB362AC7Bull;

struct Shared {
    fuel::Tank tank;
    uint16_t version = 0;  // counted per vehicle, as CONTROLS and TOW: a new owner's is newer than the last one's
    uint64_t nextAt = 0;
};
std::map<uint16_t, Shared> g_tanks;
bool g_broken = false;
int g_lines = 0;

// How full it is; false: no tank. `ok` false: the native faulted.
bool level(Vehicle v, float& full, bool& ok) {
    __try {
        float cap = -1.0f, in = -1.0f;
        vh::invoke<void>(kGet, v, &cap, &in);
        ok = true;
        if (!(cap > 0.0f && cap < 100000.0f && in >= 0.0f)) return false;
        full = in < cap ? in / cap : 1.0f;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { ok = false; return false; }
}
bool fill(Vehicle v, float full) {
    __try {
        vh::invoke<void>(kSet, v, full);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void look(uint16_t net, Vehicle v, bool ours, Shared& t, uint64_t now) {
    if (now < t.nextAt || !v.valid() || !ENTITY::DOES_ENTITY_EXIST(v)) return;
    t.nextAt = now + fuel::kLookMs;
    float full = 0.0f;
    bool ok = false;
    if (!level(v, full, ok)) {
        if (!ok) logf("fuel: GET_VEHICLE_PETROL_CAPACITY_AND_LEVEL faulted (guarded): petrol is not shared"), g_broken = true;
        return;
    }
    const fuel::Do what = t.tank.step(v.a ^ v.b * 0x9E3779B97F4A7C15ull, ours, full, now);
    if (what == fuel::Do::Fill) {
        const float to = fuel::unpack(t.tank.said);
        if (!fill(v, to)) {
            logf("fuel: SET_PETROL_LEVEL_FRACTION faulted (guarded): petrol is not shared");
            g_broken = true;
        } else if (++g_lines <= 60) {
            logf("fuel: vehicle %u's tank set from %.1f %% to its owner's %.1f %%", net, full * 100.0f, to * 100.0f);
        }
    } else if (what == fuel::Do::Say) {
        Item it;
        it.kind = ITEM_NODE;
        it.net = net;
        it.node = fuel::NODE_FUEL;
        it.version = ++t.version;
        it.data = fuel::write(t.tank.said);
        g_relSend.push(it);
        if (++g_lines <= 60) logf("fuel: our vehicle %u has %.1f %% in its tank; sent", net, full * 100.0f);
    }
}

// Each frame; each vehicle is looked at once a second.
void step(uint64_t now) {
    if (g_broken || g_myId < 0) return;
    for (auto& [local, mv] : g_myVehicles) {
        if (!mv.net) continue;
        look(mv.net, mv.veh, true, g_tanks[mv.net], now);
        if (g_broken) return;
    }
    for (auto& [net, t] : g_tanks) {
        if (now < t.nextAt) continue;
        auto r = g_remotes.find(net);
        if (r == g_remotes.end() || r->second.kind != ENTITY_VEHICLE || !r->second.spawned || r->second.left) continue;
        look(net, r->second.ped, false, t, now);
        if (g_broken) return;
    }
}

// A FUEL node on a vehicle. false: not one.
bool onNode(uint16_t net, uint8_t node, uint16_t version, const std::vector<uint8_t>& d, uint64_t now) {
    if (node != fuel::NODE_FUEL) return false;
    uint16_t v = 0;
    if (!fuel::read(d, v)) return true;
    Shared& t = g_tanks[net];
    t.version = version;
    t.tank.heard(v, now);
    t.nextAt = 0;
    return true;
}

// A vehicle came into our range, or took this id: its nodes follow.
void onEntity(uint16_t net) { g_tanks.erase(net); }

// After WELCOME: the vehicles' ids are the new server's.
void hello() { g_tanks.clear(); }

}  // namespace fuelsync
