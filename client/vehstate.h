// A vehicle's state as it goes between games (NODE_VEHSTATE, docs/PROTOCOL.md): its parts, whether it burns out,
// its lights and its preset. No game here (wire_test.cpp checks it); the game side is vehsync.h.
//
// The six bytes of parts, what counts as a change and health 0..1 to 0..250 are from ReVIved-MP
// (https://github.com/ReVIvedMP/ReVIved-MP, commit 60ea182), client/src/game/dedicated.rs (VehNatives,
// veh_status_tick), GPL-3.0-or-later, Copyright (c) the ReVIvedMP contributors. Changed: written in C++, with the
// flags and the preset beside them, and the test for a repair.
#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vehstate {

// The next free node (anim.h has 6 and 7). A client or a server that does not know it ignores or passes it on.
constexpr uint8_t NODE_VEHSTATE = 8;
constexpr size_t kSize = 11, kSizePaint = 19;

// parts: [doors fully open, doors broken off, tyres burst, windows gone, body health x 250, engine health x 250];
// bit = door, wheel or window index.
enum : int { kDoorsOpen = 0, kDoorsBroken = 1, kTyres = 2, kWindows = 3, kBody = 4, kEngine = 5, kParts = 6 };
// flags. The two lights bits mean something only with kLightsKnown (the sender could read them). Both indicators: the
// hazard lights.
constexpr uint8_t kBurnout = 1, kLights = 2, kHighBeams = 4, kSiren = 8, kIndicatorLeft = 16, kIndicatorRight = 32,
                  kLightsKnown = 64, kPaintKnown = 128;
// flags2: one more byte after everything above (11 or 19 bytes), sent only when not 0; an older reader stops before
// it.
//   bit 0: kWrecked (vehicle blew up)
//   bit 1: kHorn (S6: horn active)
//   bit 2: kEngineOn (S6: engine running)
//   bit 3: kSirenAudio (S6: siren audio active)
//   bit 4: kDoorsLocked (S8: doors locked)
//   bit 5: kRadioKnown (S7: 4-byte u32 radio station index/hash follows flags2)
//   bit 6: kBodyKnown (D15, D17: two more bytes follow, after the radio if it is there: u8 dirt 0..15, u8 flags3)
constexpr uint8_t kWrecked = 1, kHorn = 2, kEngineOn = 4, kSirenAudio = 8, kDoorsLocked = 16, kRadioKnown = 32, kBodyKnown = 64;
// flags3 (with kBodyKnown). bit 0: the convertible roof is down or going down. bit 1: the vehicle is on fire (D14).
// bit 2: kEngineOn is what the sender's game says of the engine. Without it (0.3.9 and before) kEngineOn only said that
// the sender sat in a vehicle whose engine was not wrecked, so its absence did not mean a stopped engine.
// bit 3: the landing gear is up or going up (K5). bit 4: the searchlight is on (K4).
// bit 5: parts have come off (D11): a u16 follows, one bit for each of kLooseBones.
// bit 6: a u8 follows (after that u16), the windows of parts[kWindows] that are only rolled down (D12).
// bit 7: a u8 follows (after those), the mud on it, 0..15 as the dirt (D17).
// One more u8 at the very end, only when it is not 0: the lights a plane or a helicopter has for flying (kFlight...). The
// game lights them for a pilot who is a player, by height, speed and landing gear, and never on a copy. Without it: off.
constexpr uint8_t kFlightLow = 1, kFlightNear = 2, kFlightAll = kFlightLow | kFlightNear;
constexpr uint8_t kRoofDown = 1, kOnFire = 2, kEngineKnown = 4, kGearUp = 8, kSearchlight = 16, kPartsOff = 32,
                  kWindowsDown = 64, kMudKnown = 128;
// Joaat of the bones of the parts that can come off and are neither doors, windows nor wheels: bumper_f, bumper_r,
// wing_lf, wing_rf, wing_lr, wing_rr, mirror_l, mirror_r, spoiler, exhaust, misc_a, misc_b, misc_c. Only ever added to at
// the end: a part's place here is its bit.
constexpr uint32_t kLooseBones[] = {0xE7A4B1F5, 0x8D48FD33, 0x1D4BD50D, 0xE89F6975, 0xD4C24393, 0xC696A560, 0x5A323121,
                                    0x70E8DE62, 0x8CB81681, 0x80116E55, 0x81840D59, 0xAFC5E9DC, 0xDCE14416};
constexpr int kLooseCount = sizeof kLooseBones / sizeof kLooseBones[0];
constexpr uint8_t kDirtSteps = 15;  // dirt is sent in 16 steps: a car gets dirty slowly, so a step is minutes of driving

struct State {
    uint8_t parts[kParts] = {0, 0, 0, 0, 250, 250};  // an undamaged vehicle with everything shut
    uint8_t flags = 0;
    uint32_t preset = 0;  // variant, paint and fitted parts in one hash (0: not known)
    uint32_t paintPri = 0, paintSec = 0;              // mod item hashes for PAINT1/PAINT2 (Kerosene vehcustom); 0 unknown
    uint8_t flags2 = 0;                               // kWrecked | kHorn | kEngineOn | kSirenAudio | kDoorsLocked | kRadioKnown
    uint32_t radioStation = 0;                        // S7: station index+1 or hash (sent when flags2 & kRadioKnown)
    uint8_t dirt = 0, flags3 = 0;                     // with flags2 & kBodyKnown: dirt 0..kDirtSteps, kRoofDown
    uint16_t loose = 0;                               // D11: kLooseBones come off (sent with flags3 & kPartsOff)
    uint8_t rolled = 0;                               // D12: of parts[kWindows], only rolled down (with flags3 & kWindowsDown)
    uint8_t mud = 0;                                  // D17: 0..kDirtSteps, with flags3 & kMudKnown
    uint8_t flight = 0;                               // D4: kFlightLow | kFlightNear, with flags2 & kBodyKnown
    bool operator==(const State& o) const {
        return std::memcmp(parts, o.parts, sizeof parts) == 0 && flags == o.flags && preset == o.preset &&
               paintPri == o.paintPri && paintSec == o.paintSec && flags2 == o.flags2 && radioStation == o.radioStation &&
               dirt == o.dirt && flags3 == o.flags3 && loose == o.loose && rolled == o.rolled && mud == o.mud && flight == o.flight;
    }
    bool operator!=(const State& o) const { return !(*this == o); }
};

// 6 bytes of parts, 1 of flags, the preset (u32, little-endian).
inline std::vector<uint8_t> data(const State& s) {
    std::vector<uint8_t> d(s.parts, s.parts + kParts);
    uint8_t flags = s.flags;
    if (s.paintPri || s.paintSec) flags = static_cast<uint8_t>(flags | kPaintKnown);
    d.push_back(flags);
    for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(s.preset >> (8 * i)));
    if (flags & kPaintKnown) {
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(s.paintPri >> (8 * i)));
        for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(s.paintSec >> (8 * i)));
    }
    uint8_t f2 = s.flags2;
    if (s.radioStation) f2 = static_cast<uint8_t>(f2 | kRadioKnown);
    if (f2) {
        d.push_back(f2);
        if (f2 & kRadioKnown) {
            for (int i = 0; i < 4; ++i) d.push_back(static_cast<uint8_t>(s.radioStation >> (8 * i)));
        }
        if (f2 & kBodyKnown) {
            d.push_back(s.dirt > kDirtSteps ? kDirtSteps : s.dirt);
            d.push_back(static_cast<uint8_t>((s.flags3 & ~(kPartsOff | kWindowsDown)) | (s.loose ? kPartsOff : 0) |
                                             (s.rolled ? kWindowsDown : 0)));
            if (s.loose) {
                d.push_back(static_cast<uint8_t>(s.loose));
                d.push_back(static_cast<uint8_t>(s.loose >> 8));
            }
            if (s.rolled) d.push_back(s.rolled);
            if (s.flags3 & kMudKnown) d.push_back(s.mud > kDirtSteps ? kDirtSteps : s.mud);
            if (s.flight) d.push_back(s.flight);
        }
    }
    return d;
}

// Longer data (a later version's) is read as far as it is known.
inline bool read(const std::vector<uint8_t>& d, State& s) {
    if (d.size() < kSize) return false;
    std::memcpy(s.parts, d.data(), kParts);
    s.flags = d[kParts];
    s.preset = 0;
    for (int i = 0; i < 4; ++i) s.preset |= static_cast<uint32_t>(d[kParts + 1 + i]) << (8 * i);
    s.paintPri = s.paintSec = 0;
    if ((s.flags & kPaintKnown) && d.size() >= kSizePaint) {
        for (int i = 0; i < 4; ++i) s.paintPri |= static_cast<uint32_t>(d[kParts + 5 + i]) << (8 * i);
        for (int i = 0; i < 4; ++i) s.paintSec |= static_cast<uint32_t>(d[kParts + 9 + i]) << (8 * i);
    }
    const size_t at2 = (s.flags & kPaintKnown) ? kSizePaint : kSize;
    s.flags2 = d.size() > at2 ? d[at2] : 0;
    s.radioStation = 0;
    size_t at3 = at2 + 1;
    if ((s.flags2 & kRadioKnown) && d.size() >= at2 + 5) {
        for (int i = 0; i < 4; ++i) s.radioStation |= static_cast<uint32_t>(d[at2 + 1 + i]) << (8 * i);
        at3 += 4;
    }
    s.dirt = s.flags3 = 0;
    s.loose = 0;
    s.rolled = 0;
    s.mud = 0;
    s.flight = 0;
    if (s.flags2 & kBodyKnown) {
        if (d.size() >= at3 + 2) {
            s.dirt = d[at3] > kDirtSteps ? kDirtSteps : d[at3];
            s.flags3 = static_cast<uint8_t>(d[at3 + 1] & ~(kPartsOff | kWindowsDown));  // said by `loose` and `rolled`
            size_t at4 = at3 + 2;
            if (d[at3 + 1] & kPartsOff) {
                if (d.size() >= at4 + 2) s.loose = static_cast<uint16_t>(d[at4] | d[at4 + 1] << 8);
                at4 += 2;
            }
            if ((d[at3 + 1] & kWindowsDown) && d.size() > at4) s.rolled = d[at4] & s.parts[kWindows];
            if (d[at3 + 1] & kWindowsDown) ++at4;
            if ((s.flags3 & kMudKnown) && d.size() > at4) s.mud = d[at4] > kDirtSteps ? kDirtSteps : d[at4];
            else s.flags3 = static_cast<uint8_t>(s.flags3 & ~kMudKnown);  // cut short: not said
            if (s.flags3 & kMudKnown) ++at4;
            if (d.size() > at4) s.flight = d[at4] & kFlightAll;
        } else {
            s.flags2 = static_cast<uint8_t>(s.flags2 & ~kBodyKnown);  // cut short: taken as not said
        }
    }
    return true;
}

// The windows of `gone` (IS_VEHICLE_WINDOW_INTACT says no) that are only rolled down: the game answers the same for one
// that is broken, rolled down or not there. It tells apart only that no glass of the vehicle is broken, so a window that
// went while none was is rolled down, and each keeps what it was found to be until it is back.
inline uint8_t rolledDown(uint8_t gone, uint8_t wasGone, uint8_t wasRolled, bool glassWhole) {
    return static_cast<uint8_t>((gone & wasGone & wasRolled) | (glassWhole ? gone & ~wasGone : 0));
}

// Whether a copy made now starts with its engine on: as its owner's, and on where its owner's game does not say.
inline bool engineAtStart(bool said, const State& s) {
    return !said || !(s.flags2 & kBodyKnown) || !(s.flags3 & kEngineKnown) || (s.flags2 & kEngineOn);
}

// A copy's engine set as its owner's (D8): from what the copy itself reads, so one the game turned on or off is mended,
// at most every kEngineMs and three times for the same (if the game keeps putting it back, it wins). Not while someone
// gets in or out, nor with us at the wheel: the engine is the game's then.
constexpr uint64_t kEngineMs = 1500, kEngineHeldMs = 10000;
struct EngineWatch {
    bool want = false;
    uint64_t at = 0;
    int tries = 0;
    bool set(bool wantOn, bool runs, bool leaveIt, uint64_t now) {
        if (wantOn != want) {
            want = wantOn;
            at = 0;
            tries = 0;
        }
        if (runs == want) {
            if (tries && now - at >= kEngineHeldMs) tries = 0;
            return false;
        }
        if (leaveIt || tries >= 3 || (tries && now - at < kEngineMs)) return false;
        at = now;
        ++tries;
        return true;
    }
};

// What a copy's radio plays: its driver's station (D9), its place in the game's list and 1; 0: off, or nobody drives it. A
// driver goes through the stations quickly: one that has stayed for kRadioMs is put on.
constexpr uint64_t kRadioMs = 400;
struct RadioWatch {
    uint32_t want = 0, plays = 0;
    uint64_t since = 0;
    bool set(uint32_t station, uint64_t now) {
        if (station != want) {
            want = station;
            since = now;
        }
        if (want == plays || now - since < kRadioMs) return false;
        plays = want;
        return true;
    }
};

// A copy's searchlight as its owner's (K4), tried as the engine is. Only one we lit is put out.
struct SearchlightWatch {
    EngineWatch watch;
    bool lit = false;
    bool set(bool wantOn, bool on, uint64_t now) {
        if (!wantOn && !on) lit = false;
        if (!watch.set(wantOn, on, !wantOn && !lit, now)) return false;
        if (wantOn) lit = true;
        return true;
    }
};

// A copy's two lights for flying as its pilot's: which are to be set now, and to what. Only those we lit are put out.
struct FlightLights {
    SearchlightWatch each[2];
    // The bits to turn on and off now, by what the pilot has and what the copy reads.
    void step(uint8_t want, uint8_t have, uint64_t now, uint8_t& on, uint8_t& off) {
        on = off = 0;
        for (int i = 0; i < 2; ++i) {
            const uint8_t bit = static_cast<uint8_t>(1 << i);
            if (each[i].set((want & bit) != 0, (have & bit) != 0, now)) (want & bit ? on : off) |= bit;
        }
    }
    uint8_t lit() const { return static_cast<uint8_t>((each[0].lit ? 1 : 0) | (each[1].lit ? 2 : 0)); }
};

// Whether a copy's headlights may be set now: a change of its driver's at once, the same again a second later.
inline bool lightsDue(uint8_t want, uint8_t lastWant, uint64_t now, uint64_t setAt) { return want != lastWant || now - setAt >= 1000; }

// K5: the landing gear, by GET_LANDING_GEAR_STATE: 0 down (also a vehicle that has none), 1 going up, 2 coming down,
// 3 up, 4 broken.
inline bool gearUp(int state) { return state == 1 || state == 3; }
// What CONTROL_LANDING_GEAR is told on a copy: 0 down, 1 up, 3 up at once; -1 nothing. Only a gear we raised is let
// down again, and a broken one is left as it is.
inline int gearOrder(bool wantUp, int state, bool raisedByUs, bool atOnce) {
    if (state < 0 || state > 3 || gearUp(state) == wantUp) return -1;
    if (wantUp) return atOnce ? 3 : 1;
    return raisedByUs ? 0 : -1;
}
// A copy's gear as its pilot's, moving as it does for him. Past about 30 m the game keeps a vehicle in a simplified form,
// and there it moves a gear at once, or not at all: one that left the runway like that keeps its wheels' last touch of the
// ground, and with a wheel on the ground the game takes no order to raise them. So while its gear has to move, a copy near
// enough to be seen is held in full simulation, and told once it is in it.
struct GearWatch {
    static constexpr float kSeen = 300.0f;  // metres: beyond, its gear moves as the game likes
    static constexpr uint64_t kWait = 2000, kRetry = 500, kRetryLoose = 3000, kLongest = 12000;  // ms
    bool raised = false;  // up because we raised it
    bool held = false;    // kept in full simulation by us
    bool spent = false;   // held for this move already, for as long as it may
    bool want = false;
    uint64_t heldAt = 0, toldAt = 0;
    int told = 0;  // orders given for this move
    struct Step {
        int order = -1;  // for CONTROL_LANDING_GEAR, -1 none
        int hold = -1;   // 1: keep it in full simulation from now, 0: no more, -1 as it is
    };
    bool busy(bool wantUp) const { return wantUp || raised || held; }
    // simplified: 1 yes, 0 no, -1 not known. young: a copy just made, whose gear is put where it belongs unseen.
    Step step(bool wantUp, int state, bool young, bool seen, int simplified, uint64_t now) {
        Step out;
        if (wantUp != want) {
            want = wantUp;
            spent = false;
            toldAt = 0;
            told = 0;
            if (held) heldAt = now;
        }
        const int order = gearOrder(wantUp, state, raised, young);
        const bool there = order < 0 && state != 1 && state != 2;
        if (held && (there || now - heldAt >= kLongest)) {
            held = false;
            spent = !there;
            out.hold = 0;
        }
        if (order < 0) {
            raised = wantUp;
            return out;
        }
        if (order != 3 && seen && !held && !spent) {
            held = true;
            heldAt = now;
            out.hold = 1;
            return out;
        }
        if (held && simplified != 0 && now - heldAt < kWait) return out;
        if (toldAt && now - toldAt < (held ? kRetry : kRetryLoose)) return out;
        toldAt = now;
        ++told;
        out.order = order;
        return out;
    }
};

// Nothing broken, nothing open, nothing burning out, not blown up.
inline bool intact(const State& s) {
    return std::memcmp(s.parts, State{}.parts, kParts) == 0 && !(s.flags & kBurnout) && !(s.flags2 & kWrecked) && !s.loose;
}

// Worth sending: health wobbles by a point or two, so a change under 8 (of 250) of it alone is not.
inline bool differs(const State& a, const State& b) {
    auto far8 = [](uint8_t x, uint8_t y) { return x > y ? x - y >= 8 : y - x >= 8; };
    return std::memcmp(a.parts, b.parts, kBody) != 0 || far8(a.parts[kBody], b.parts[kBody]) ||
           far8(a.parts[kEngine], b.parts[kEngine]) || a.flags != b.flags || a.preset != b.preset || a.paintPri != b.paintPri ||
           a.paintSec != b.paintSec || a.flags2 != b.flags2 || a.radioStation != b.radioStation || a.dirt != b.dirt ||
           a.rolled != b.rolled || a.mud != b.mud || a.flight != b.flight || a.flags3 != b.flags3 || a.loose != b.loose;
}

// A copy that has `have` cannot get to `want` part by part: something broken there is whole again here (a repair),
// and only the game's own repair puts a part back. Bits both have (parts a model lacks read as gone) do not count.
inline bool needsRepair(const uint8_t (&have)[kParts], const uint8_t (&want)[kParts]) {
    for (int i : {kDoorsBroken, kTyres, kWindows})
        if (have[i] & ~want[i]) return true;
    return want[kBody] == 250 && want[kEngine] == 250 && (have[kBody] <= 242 || have[kEngine] <= 242);
}

// D11: a copy that lost parts its owner's has again, with the owner's whole: the game's repair puts them back.
inline bool looseRepair(uint16_t have, const State& want) {
    return (have & ~want.loose) && want.parts[kBody] == 250 && want.parts[kEngine] == 250;
}

// C12: windows and tyres we break on a copy of someone else's vehicle (KIND_VEH_HIT, after HELLO_VEH_HITS). Only the six
// a VEHSTATE carries.
constexpr uint8_t kHitMask = 0x3F;

// What to tell the copy's owner: broken here (`real`, read from the copy), not put there by us (`have`), not said
// by its owner (`want`) and not told already (`told`). A bit its owner just repaired is still in `have`: not a hit.
inline uint8_t brokenHere(uint8_t real, uint8_t have, uint8_t want, uint8_t told) {
    return static_cast<uint8_t>(real & ~have & ~want & ~told & kHitMask);
}

// C12: the health our shots take from the engine or the petrol tank of a copy, told to its owner in KIND_VEH_HIT.
// Looked at now and then: a drop while the game says we damaged the copy is ours, and is told a look later, unless an
// explosion of ours was near in time: that one is shown, and hurts the car, in its owner's game too.
constexpr uint64_t kBlastMs = 1500;
struct HurtWatch {
    uint8_t last = 250, fresh = 0, owed = 0;
    bool known = false;
    void look(uint8_t real, bool byUs) {
        if (known && byUs && real < last) fresh = static_cast<uint8_t>(fresh + (last - real) > 250 ? 250 : fresh + (last - real));
        last = real;
        known = true;
    }
    // Its health was set here as its owner's: not a hit.
    void put(uint8_t to) {
        last = to;
        known = true;
    }
    uint8_t tell(bool blast) {
        const uint8_t t = blast ? 0 : owed;
        owed = blast ? 0 : fresh;
        fresh = 0;
        return t;
    }
};

// Which of the street's cars are read now: `n` of them after the one read last, round and round, so each has its turn.
inline std::vector<uint16_t> turns(std::vector<uint16_t> nets, uint16_t& last, size_t n) {
    std::sort(nets.begin(), nets.end());
    auto at = std::upper_bound(nets.begin(), nets.end(), last);
    std::rotate(nets.begin(), at, nets.end());
    if (nets.size() > n) nets.resize(n);
    if (!nets.empty()) last = nets.back();
    return nets;
}

// D2: a door's bit from how far it is open (0 shut, 1 fully open). The game's own "fully open" is over 0.99: a trunk or
// a door left ajar was sent as shut. Two thresholds, so a door that swings does not send at every swing.
constexpr float kDoorOpens = 0.3f, kDoorShuts = 0.1f;
inline bool doorOpen(float ratio, bool was) { return was ? ratio > kDoorShuts : ratio >= kDoorOpens; }

// D2: doors opened or shut here on a copy of someone else's vehicle (KIND_VEH_DOORS, after HELLO_VEH_DOORS).
// A door counts only once the copy had it as its owner says (`agreed`): one that never got there (a door this copy
// lacks, or still on its way) is not our doing. It is told when two looks in a row show the same, once (`told`).
struct DoorWatch {
    uint8_t want = 0, agreed = 0, seen = 0, told = 0;
    // `real` read from the copy, `owner` what its owner says, `broken` doors off on either. Returns the doors to tell.
    uint8_t look(uint8_t real, uint8_t owner, uint8_t broken) {
        const uint8_t moved = static_cast<uint8_t>(want ^ owner);
        want = owner;
        agreed = static_cast<uint8_t>(agreed & ~moved);
        told = static_cast<uint8_t>(told & ~moved);
        const uint8_t off = static_cast<uint8_t>((real ^ owner) & ~broken & kHitMask);
        agreed = static_cast<uint8_t>(agreed | (~off & kHitMask));
        told = static_cast<uint8_t>(told & off);
        const uint8_t ours = static_cast<uint8_t>(off & agreed & ~told);
        const uint8_t tell = static_cast<uint8_t>(ours & seen);
        seen = static_cast<uint8_t>(ours & ~tell);
        told = static_cast<uint8_t>(told | tell);
        return tell;
    }
};

// A window broken while the copy is in front of us breaks (SMASH_VEHICLE_WINDOW: glass falls); one already gone when
// the copy is made is removed (REMOVE_VEHICLE_WINDOW), as before.
constexpr uint64_t kSmashAfterMs = 5000;
inline bool smashLive(uint64_t copyAgeMs) { return copyAgeMs >= kSmashAfterMs; }

// The paint item in a slot from what the game's reader (0x5F92584040AFFA8B) answered, 0: none or not known. It answers 0
// for an empty slot or a vehicle without mods, -1 for a vehicle it cannot resolve, and leaves the slot itself in the
// result when it does not run.
inline uint32_t paintItem(uint32_t answer, uint32_t slot) {
    return answer == slot || answer == 0xFFFFFFFFu ? 0 : answer;
}

// A copy's paint is not its driver's. An item the driver's game did not say (0) asks for nothing.
inline bool paintDiffers(uint32_t havePri, uint32_t haveSec, uint32_t wantPri, uint32_t wantSec) {
    return (wantPri && havePri != wantPri) || (wantSec && haveSec != wantSec);
}

// Health 0..1, as this build's natives have it, to 0..250 and back.
inline uint8_t health(float v) {
    if (!(v >= 0.f)) return v < 0.f ? 0 : 250;  // not a number: taken as whole
    return static_cast<uint8_t>(v >= 1.f ? 250 : v * 250.f + 0.5f);
}

}  // namespace vehstate
