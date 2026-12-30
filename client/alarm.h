// Car alarms between games (D16), with no game: alarm_test.exe checks it. The game side is crimesync.h.
//
// The game that has a car tells when its alarm starts and ends (CRIME_EVENT, kind 6): its loc_hash is the car's net id
// with kTag over it. Here that car's copy, and no other, is made to sound, also when it is made a while later.
//
// Read in the game's code (1.0.2.1): SET_VEHICLE_ALARM only says that a car has an alarm (one bit); it sounds nothing.
// START_VEHICLE_ALARM sets that bit and sounds it for 60 s or more, unless it sounds already.
// IS_VEHICLE_ALARM_ACTIVATED is whether that time is still running.
// Neither ends one that sounds (crimesync.h, endAlarm).
#pragma once
#include <cstdint>
#include <map>

namespace alarm {

constexpr uint32_t kTag = 0xA1A00000u;
constexpr uint64_t kJoinMs = 30000;  // a copy made this long after the start still sounds; later it would sound on alone

inline uint32_t locOf(uint16_t net) { return kTag | net; }
// 0: not a car's.
inline uint16_t netOf(uint32_t loc) { return (loc & 0xFFFF0000u) == kTag ? static_cast<uint16_t>(loc & 0xFFFFu) : uint16_t{0}; }

enum class Do { Nothing, Start, Stop };

struct Alarms {
    struct Told {
        bool on;
        uint64_t at;
    };
    std::map<uint16_t, Told> told;  // the cars whose copy is still to be told

    void hear(uint32_t loc, bool on, uint64_t now) {
        if (const uint16_t net = netOf(loc)) told[net] = {on, now};
    }
    // The copy of car `net` is here, and its alarm sounds or not: what to do, once each time its game told something.
    Do step(uint16_t net, bool sounding, uint64_t now) {
        auto f = told.find(net);
        if (f == told.end()) return Do::Nothing;
        const Told t = f->second;
        told.erase(f);
        if (now - t.at > kJoinMs || t.on == sounding) return Do::Nothing;
        return t.on ? Do::Start : Do::Stop;
    }
    void forget(uint64_t now) {
        for (auto it = told.begin(); it != told.end();) it = now - it->second.at > kJoinMs ? told.erase(it) : ++it;
    }
};

}  // namespace alarm
