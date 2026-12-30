// Reads a vehicle's engine and gearbox from the game for GetVehicleDrivetrain. Only a held clutch writes to the game.
// Included by vimp.cpp after animsync.h (the checks are in drivetrain.h). Addresses and layout: docs/ENGINE-ADDRESSES.md.
#pragma once

namespace drivetrainread {
using drivetrain::Raw, drivetrain::Readings, drivetrain::kMaxGears, drivetrain::kMaxEngines;
constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1
// A component of a vehicle by its id (the u32 at the vehicle's +0x9C); 0: it has none.
constexpr GameFn kSimple{0x00575280, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x23,0x81,0xE1}, "simple vehicle"};
constexpr GameFn kGearbox{0x05056860, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x3A,0x81,0xE1}, "gearbox"};
constexpr GameFn kEngine{0x050572A0, {0x89,0xC8,0x25,0x00,0x00,0x3E,0x00,0x3D,0x00,0x00,0x04,0x00,0x75,0x3A,0x81,0xE1}, "engine"};
constexpr GameFn kHeatRead{0x03CFD7A0, {0xC5,0xFA,0x10,0x42,0x68,0xC3,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}, "engine temperature"};
constexpr GameFn kSound{0x0506C3D0, {0xE9,0x4B,0x6D,0xD6,0xFF,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC,0xCC}, "vehicle sound"};
constexpr GameFn kSoundUse{0x0083D711, {0x48,0x8B,0x01,0xFF,0x90,0x60,0x01,0x00,0x00,0x48,0x89,0xC1,0xBA,0x3E,0x9F,0xCB}, "sound parts"};
constexpr GameFn kSoundPart{0x04DD9C70, {0x48,0x83,0xEC,0x28,0xE8,0x17,0x00,0x00,0x00,0x48,0x85,0xC0,0x74,0x08,0x48,0x8B}, "sound part"};
constexpr GameFn kTurboUse{0x00A9F3B5, {0xC5,0xFA,0x10,0x56,0x68,0x48,0x8B,0x4E,0x40,0xBA,0xF8,0x02,0xCF,0x5E,0xE8,0xE8}, "turbo level"};
// The game's own clutch: its position (+0x54) moves towards the target every physics step, and +0x58 comes out of it.
constexpr GameFn kClutchTarget{0x0519D741, {0xC5,0x7A,0x11,0x6E,0x60,0xC4,0xE2,0x79,0x18,0x05,0xFD,0x97,0xE2,0x00,0xC5,0x7A}, "clutch target"};
// The jump to 0x0519C6A0, its only caller, in its place: MinHook cannot copy the start of that function.
constexpr GameFn kClutchSlips{0x0519C615, {0xE9,0x86,0x00,0x00,0x00,0xC4,0xE2,0x79,0x18,0x05,0xB5,0xA8,0xE2,0x00,0xC5,0xF8}, "clutch slips"};
constexpr GameFn kClutchThrottle{0x0519DA80, {0x41,0x56,0x56,0x57,0x55,0x53,0x48,0x83,0xEC,0x50,0xC5,0x78,0x29,0x44,0x24,0x40}, "clutch throttle"};
constexpr GameFn kClutchValue{0x0519D8B9, {0xC5,0xFA,0x11,0x46,0x58,0xC4,0xC1,0x32,0x5E,0xC0,0xC5,0x78,0x28,0x44,0x24,0x40}, "clutch value"};
constexpr GameFn kClutchSlip{0x0519C6E9, {0x88,0x4E,0x6C,0x48,0x83,0xC4,0x40,0x5E,0xC3,0x31,0xC9,0xEB,0xE7,0xCC,0xCC,0xCC}, "clutch slip"};
constexpr uint32_t kTurboType = 0x0662EF90, kTurbo = 0x63CB9F3E;  // joaat("turbo")
constexpr uint32_t kCodeEnd = 0x05F41000;
constexpr size_t kEngineSize = 0x120;
drivetrain::ClutchHold g_clutch;

template <typename T> T at(uintptr_t p, size_t offset) { return *reinterpret_cast<const T*>(p + offset); }
inline uintptr_t gameBase() { return reinterpret_cast<uintptr_t>(vimp::host::gameBase()); }
inline bool aligned(uintptr_t p) { return p >= 0x10000 && p < 0x800000000000ull && !(p & 7); }
inline uintptr_t part(uintptr_t base, const GameFn& f, uint32_t id) {
    return reinterpret_cast<uintptr_t (*)(uint32_t)>(base + f.rva)(id);
}

bool supported(uintptr_t base) {
    static const bool ok = [base] {
        if (::vimp::gamehost::runtime_info().game_build_stamp() != kBuild) return false;
        for (const GameFn* f : {&kSimple, &kGearbox, &kEngine, &kHeatRead})
            if (!headMatches(base, *f)) {
                logf("drivetrain: off: the %s at +0x%X is not what the dump has (%s)", f->what, f->rva, headText(base, f->rva).c_str());
                return false;
            }
        return true;
    }();
    return ok;
}

bool turboSupported(uintptr_t base) {
    static const bool ok = headMatches(base, kSound) && headMatches(base, kSoundUse) && headMatches(base, kSoundPart) &&
                           headMatches(base, kTurboUse);
    return ok;
}

bool clutchSupported(uintptr_t base) {
    static const bool ok = headMatches(base, kClutchTarget) && headMatches(base, kClutchValue) &&
                           headMatches(base, kClutchSlip);
    return ok;
}

float readTurbo(uintptr_t base, uint32_t id) {
    __try {
        const uintptr_t sound = part(base, kSound, id);
        if (!aligned(sound) || !aligned(at<uintptr_t>(sound, 0))) return -1;
        const uintptr_t getter = at<uintptr_t>(at<uintptr_t>(sound, 0), 0x160);
        if (getter < base + 0x1000 || getter >= base + kCodeEnd) return -1;
        const uintptr_t parts = reinterpret_cast<uintptr_t (*)(uintptr_t)>(getter)(sound);
        if (!aligned(parts)) return -1;
        const uintptr_t turbo = reinterpret_cast<uintptr_t (*)(uintptr_t, uint32_t)>(base + kSoundPart.rva)(parts, kTurbo);
        if (!aligned(turbo) || at<uintptr_t>(turbo, 0) != base + kTurboType || at<uintptr_t>(turbo, 0x40) != sound) return -1;
        return at<float>(turbo, 0x68);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return -1;
    }
}

const char* sample(uintptr_t base, Entity vehicle, Raw& raw, uint32_t& id) {
    __try {
        const uintptr_t object = carFn<uintptr_t (*)(const void*)>(2)(&vehicle);
        if (!object) return "invalid vehicle";
        id = at<uint32_t>(object, 0x9C);
        if ((id & 0x3E0000) != 0x40000) return "not a vehicle";
        if (part(base, kSimple, id)) return "the vehicle is too far away";
        const uintptr_t gearbox = part(base, kGearbox, id), engine = part(base, kEngine, id);
        if (!aligned(gearbox) || !aligned(engine)) return "the vehicle has no engine";
        const uintptr_t box = gearbox + 0x10, ratios = at<uintptr_t>(box, 0x28), engines = at<uintptr_t>(engine, 0xF0);
        if (!aligned(ratios) || !aligned(engines)) return "the vehicle has no engine";
        raw.slots = at<int>(box, 0xD4);
        raw.first = at<int>(box, 0xE8);
        raw.reverse = at<int>(box, 0xE4);
        raw.gear = at<int>(box, 0xC4);
        raw.next = at<int>(box, 0xCC);
        raw.finalDrive = at<float>(box, 0x78);
        raw.clutch = at<float>(box, 0x58);
        raw.drive = at<int>(box, 0x50);
        raw.travel = at<float>(box, 0x54);
        raw.slipping = at<uint8_t>(box, 0x6C) != 0;
        for (int i = 0; i < raw.slots && i < kMaxGears; ++i) raw.ratios[i] = at<float>(ratios, i * sizeof(float));
        raw.speed = at<float>(engines, 0x34);
        raw.limit = at<float>(engines, 0x70);
        raw.idle = at<float>(engines, 0x74);
        raw.engines = at<int>(engine, 0xEC);
        for (int i = 0; i < raw.engines && i < kMaxEngines; ++i) {
            const uintptr_t e = engines + kEngineSize * i;
            raw.load += at<float>(e, 0x44);
            raw.heat += at<float>(e, 0x68);
            raw.combustion |= at<uint8_t>(e, 0xED) == 0;
        }
        return nullptr;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return "unreadable vehicle";
    }
}

// With the script lock held. 0: no gearbox.
uintptr_t boxOf(uintptr_t base, uint32_t id) {
    __try {
        const uintptr_t gearbox = part(base, kGearbox, id);
        return aligned(gearbox) ? gearbox + 0x10 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

const char* get(Entity vehicle, Readings& out) {
    const auto base = gameBase();
    if (!base || !carFnsReady() || !supported(base)) return "unverified game build";
    if (!vehicle.valid()) return "invalid vehicle";
    if (!scriptLock()) return "unreadable vehicle";
    Raw raw;
    uint32_t id = 0;
    const char* error = sample(base, vehicle, raw, id);
    if (!error && turboSupported(base)) raw.turbo = readTurbo(base, id);
    float wheels = 0;
    const bool watched = !error && g_clutch.wheels(boxOf(base, id), wheels);
    scriptUnlock();
    if (!error) error = drivetrain::read(raw, out);
    out.watched = watched;
    out.wheelRpm = wheels * drivetrain::kRpm;
    return error;
}

// The game moves the clutch every physics step, from open to closed in about 0.1 s: a write from a script is gone before the
// next frame. So a held clutch is put back right after that, where the step goes on to ask whether it slips. That function is
// also given the speeds of both sides: the engine's, and the wheels' through the gear.
using ClutchSlip = void (*)(uintptr_t box, float torque, float engine, float wheels, float dt);
ClutchSlip g_clutchSlip = nullptr;

void clutchSlip(uintptr_t box, float torque, float engine, float wheels, float dt) {
    float value;
    if (g_clutch.holds(box, GetTickCount64(), value)) {
        *reinterpret_cast<float*>(box + 0x54) = value;
        *reinterpret_cast<float*>(box + 0x58) = value;
    }
    g_clutch.turning(box, wheels);
    g_clutchSlip(box, torque, engine, wheels, dt);
}

// Just before that, in any gear but first and reverse, the game lifts the throttle while the clutch (+0x58) is not at its
// target (+0x60), as a driver does in a gear change: held open, the engine would not rev. So here the target is where it is
// held. Only here: elsewhere an open clutch the game wants closed is what stops the automatic from changing up.
using ClutchThrottle = void (*)(uintptr_t box, float* throttle, float handbrake, uint64_t flag, float, float, uint64_t, float, float);
ClutchThrottle g_clutchThrottle = nullptr;

void clutchThrottle(uintptr_t box, float* throttle, float handbrake, uint64_t flag, float a, float b, uint64_t c, float d, float e) {
    float value;
    if (!g_clutch.holds(box, GetTickCount64(), value)) return g_clutchThrottle(box, throttle, handbrake, flag, a, b, c, d, e);
    float& target = *reinterpret_cast<float*>(box + 0x60);
    const float wanted = target;
    target = *reinterpret_cast<float*>(box + 0x58);
    g_clutchThrottle(box, throttle, handbrake, flag, a, b, c, d, e);
    target = wanted;
}

bool hookAt(uintptr_t base, const GameFn& f, void* ours, void** theirs) {
    const auto target = reinterpret_cast<void*>(base + f.rva);
    auto status = MH_CreateHook(target, ours, theirs);
    if (status == MH_OK) {
        status = MH_EnableHook(target);
        if (status == MH_OK) return true;
        MH_RemoveHook(target);
    }
    logf("clutch: the %s at +0x%X: %s", f.what, f.rva, MH_StatusToString(status));
    *theirs = nullptr;
    return false;
}

bool hookClutch(uintptr_t base) {
    static const bool ok = [base] {
        if (!headMatches(base, kClutchSlips) || !headMatches(base, kClutchThrottle)) return false;
        const auto status = MH_Initialize();
        if (status != MH_OK && status != MH_ERROR_ALREADY_INITIALIZED) return false;
        return hookAt(base, kClutchThrottle, reinterpret_cast<void*>(&clutchThrottle), reinterpret_cast<void**>(&g_clutchThrottle)) &&
               hookAt(base, kClutchSlips, reinterpret_cast<void*>(&clutchSlip), reinterpret_cast<void**>(&g_clutchSlip));
    }();
    static const bool logged = [] { logf("clutch: %s", ok ? "hooked" : "off: not hooked"); return true; }();
    (void)logged;
    return ok;
}

void shutdown() {
    const auto base = gameBase();
    if (g_clutchThrottle) MH_DisableHook(reinterpret_cast<void*>(base + kClutchThrottle.rva));
    if (g_clutchSlip) MH_DisableHook(reinterpret_cast<void*>(base + kClutchSlips.rva));
}

// 1 gives the clutch back to the game, which closes it. Anything else holds it there until the next call, or lapses.
const char* setClutch(Entity vehicle, float value) {
    const auto base = gameBase();
    if (!base || !carFnsReady() || !supported(base) || !clutchSupported(base) || !hookClutch(base)) return "unverified game build";
    if (!vehicle.valid()) return "invalid vehicle";
    if (!scriptLock()) return "unreadable vehicle";
    Raw raw;
    uint32_t id = 0;
    const char* error = sample(base, vehicle, raw, id);
    const uintptr_t box = error ? 0 : boxOf(base, id);
    if (!error) error = drivetrain::clutchRefusal(raw, value);
    if (!error && !box) error = "unreadable vehicle";
    if (!error) value < 1.f ? g_clutch.hold(box, value, GetTickCount64()) : g_clutch.release(box);
    scriptUnlock();
    return error;
}
}  // namespace drivetrainread
