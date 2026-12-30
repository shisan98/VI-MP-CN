// GetVehicleDrivetrain: what a vehicle's engine and gearbox are doing, checked and in script units. No game here
// (drivetrain_test.exe); drivetrainread.h fills Raw from the game.
#pragma once
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <vector>

namespace drivetrain {
constexpr int kMaxGears = 16, kMaxEngines = 16;
constexpr float kRpm = 9.549296586f;  // rad/s to rpm

// As the game keeps it: gears are indexes into `ratios`, engine speeds are in rad/s.
struct Raw {
    int slots = 0, first = 0, reverse = -1, gear = 0, next = 0;
    float ratios[kMaxGears] = {};
    float finalDrive = 0, clutch = 0;
    float speed = 0, idle = 0, limit = 0;
    int engines = 0;
    float load = 0, heat = 0;  // of all the engines together
    bool combustion = false;
    int drive = 0;             // how the engine drives the wheels: 1 and 2 through a clutch that slips, 0 without one
    float travel = 0;          // where the clutch is; `clutch` comes out of it
    bool slipping = false;
    float turbo = -1;          // the level of the turbo's sound; -1: no such sound now
};

struct Readings {
    int gear = 0, next = 0;    // 1 is first, -1 reverse
    bool hasReverse = false;
    std::vector<float> ratios; // forward gears
    float finalDrive = 0, clutch = 0, rpm = 0, idleRpm = 0, maxRpm = 0, load = 0, temperature = 0;
    bool electric = false;
    float turbo = -1;
    bool slipping = false;     // the clutch: engine and wheels turn at different speeds
    bool watched = false;      // wheelRpm is known: this is the last vehicle whose clutch a script set
    float wheelRpm = 0;        // the engine speed the wheels ask for in this gear
};

inline bool within(float v, float low, float high) { return std::isfinite(v) && v >= low && v <= high; }

// null: `out` is good. Anything outside what a vehicle can have means the memory is not what we take it for.
inline const char* read(const Raw& raw, Readings& out) {
    out = {};
    if (raw.slots < 1 || raw.slots > kMaxGears || raw.first < 0 || raw.first >= raw.slots || raw.reverse < -1 ||
        raw.reverse >= raw.first || raw.gear < 0 || raw.gear >= raw.slots)
        return "unsupported gearbox";
    if (!within(raw.finalDrive, 0.0001f, 200.f) || !within(raw.clutch, 0.f, 1.f)) return "unsupported gearbox";
    if (!within(raw.speed * kRpm, 0.f, 40000.f) || !within(raw.limit * kRpm, 1000.f, 25000.f) ||
        !within(raw.idle * kRpm, 0.f, raw.limit * kRpm))
        return "unsupported engine";
    if (raw.engines < 1 || raw.engines > kMaxEngines || !within(raw.load, -100.f, 100.f) ||
        !within(raw.heat / raw.engines, -90.f, 350.f))
        return "unsupported engine";
    const auto gear = [&](int slot) { return slot == raw.reverse ? -1 : slot - raw.first + 1; };
    for (int i = raw.first; i < raw.slots; ++i) {
        if (!within(raw.ratios[i], 0.0001f, 100.f)) return "unsupported gearbox";
        out.ratios.push_back(raw.ratios[i]);
    }
    out.gear = gear(raw.gear);
    out.next = raw.next >= 0 && raw.next < raw.slots ? gear(raw.next) : out.gear;
    out.hasReverse = raw.reverse >= 0;
    out.finalDrive = raw.finalDrive;
    out.clutch = raw.clutch;
    out.rpm = raw.speed * kRpm;
    out.idleRpm = raw.idle * kRpm;
    out.maxRpm = raw.limit * kRpm;
    out.load = raw.load;
    out.temperature = raw.heat / raw.engines;
    out.electric = !raw.combustion;
    out.turbo = within(raw.turbo, 0.f, 4.f) ? raw.turbo : -1;
    out.slipping = raw.slipping;
    return nullptr;
}

// null: the clutch can be held at `value`.
inline const char* clutchRefusal(const Raw& raw, float value) {
    Readings unused;
    if (const char* error = read(raw, unused)) return error;
    if (!within(value, 0.f, 1.f)) return "the clutch goes from 0 to 1";
    if (raw.drive != 1 && raw.drive != 2) return "the vehicle has no clutch";
    if (!within(raw.travel, 0.f, 1.f)) return "unsupported gearbox";
    return nullptr;
}

// The one gearbox whose clutch a script holds. Written on the script thread, read on the physics ones. It lapses by itself,
// so a script that stops never leaves a car without its clutch. The speed of its wheels stays known after that.
class ClutchHold {
public:
    static constexpr uint64_t kLapseMs = 250;
    void hold(uintptr_t box, float value, uint64_t now) {
        watch(box);
        value_.store(value, std::memory_order_relaxed);
        until_.store(now + kLapseMs, std::memory_order_relaxed);
        box_.store(box, std::memory_order_release);
    }
    void release(uintptr_t box) {
        watch(box);
        box_.compare_exchange_strong(box, 0);
    }
    bool holds(uintptr_t box, uint64_t now, float& value) const {
        if (!box || box_.load(std::memory_order_acquire) != box || now >= until_.load(std::memory_order_relaxed)) return false;
        value = value_.load(std::memory_order_relaxed);
        return true;
    }
    // rad/s at the engine's side of the gearbox, from the physics step.
    void turning(uintptr_t box, float speed) {
        if (box && watched_.load(std::memory_order_relaxed) == box) wheels_.store(speed, std::memory_order_relaxed);
    }
    bool wheels(uintptr_t box, float& speed) const {
        if (!box || watched_.load(std::memory_order_relaxed) != box) return false;
        speed = wheels_.load(std::memory_order_relaxed);
        return std::isfinite(speed);
    }

private:
    static constexpr float kUnknown = std::numeric_limits<float>::quiet_NaN();
    void watch(uintptr_t box) {
        if (watched_.load(std::memory_order_relaxed) == box) return;
        wheels_.store(kUnknown, std::memory_order_relaxed);
        watched_.store(box, std::memory_order_relaxed);
    }
    std::atomic<uintptr_t> box_{0}, watched_{0};
    std::atomic<float> wheels_{kUnknown};
    std::atomic<uint64_t> until_{0};
    std::atomic<float> value_{1.f};
};
}  // namespace drivetrain
