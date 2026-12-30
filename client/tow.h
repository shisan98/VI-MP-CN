// Towing a trailer, or a car on a tow truck's hook (V13), with no game: tow_test.exe checks it. The game side is towsync.h.
//
// A trailer has no driver, so nobody shared it: the others saw the truck alone, or the trailer left behind. Now who
// drives the truck shares what it tows as one of their own vehicles, and says on the truck which one it is: NODE_TOW
// (30, on a vehicle, from its owner: u16 the trailer's net id, 0 none, and u8 how it is held: 0 or absent a trailer's
// hitch, 1 a tow truck's hook; the server passes it on as any node, an older client reads the id alone or ignores it). The others draw both by their poses, as any car, with no collision between the two.
// Who takes the wheel of a truck that tows gets the trailer too: they ask for it (KIND_PUSH, as for a car no one drives)
// and hook it on in their game.
// A car on a tow truck's hook goes the same way. It can have a player at its wheel, which a trailer cannot: then it stays
// theirs (the server gives it to nobody else) and our truck lets go of it.
#pragma once
#include <cstdint>
#include <vector>

namespace tow {

constexpr uint8_t NODE_TOW = 30;
constexpr uint64_t kOffMs = 500;       // no trailer for this long: unhooked (not a frame's hiccup)
constexpr uint64_t kAskMs = 1000;      // the trailer is asked for this often
constexpr uint64_t kGiveUpMs = 12000;  // ... and hooked on within this since we took the truck, or it stays where it is
constexpr uint64_t kHookMs = 700;      // a hook that did not take is tried again after this
constexpr float kHookM = 10.0f;        // how far the game may look for the hitch

constexpr uint8_t kTrailerHitch = 0, kTowHook = 1;  // how it is held

inline std::vector<uint8_t> write(uint16_t trailer, uint8_t how) {
    return {static_cast<uint8_t>(trailer), static_cast<uint8_t>(trailer >> 8), how};
}
// `how`: a kind this build does not know is held as a trailer.
inline bool read(const std::vector<uint8_t>& d, uint16_t& trailer, uint8_t& how) {
    if (d.size() < 2) return false;
    trailer = static_cast<uint16_t>(d[0] | d[1] << 8);
    how = d.size() > 2 && d[2] == kTowHook ? kTowHook : kTrailerHitch;
    return true;
}

enum class Do { None, Share, Ask, Hook, LetGo };

// What the game and our books say of the truck we drive.
struct In {
    uint16_t truck = 0;       // its net id (0: not known yet)
    bool tows = false;        // the game has a trailer on it
    uint16_t trailer = 0;     // that trailer's net id, 0: nobody shares it (or we do and have no id yet)
    bool trailerOurs = false; // it is one of our vehicles
    bool driven = false;      // another player is at its wheel
    uint16_t said = 0;        // what the truck's node says it tows
    bool saidHere = false;    // ... that trailer is in our game
    bool saidOurs = false;    // ... and is ours
};

struct Driver {
    uint16_t truck = 0;
    uint64_t since = 0;    // we drive this truck since then
    bool towed = false;    // it towed here since then: from now on the node follows the game
    bool gaveUp = false;
    uint64_t offAt = 0, askedAt = 0, hookedAt = 0;

    // Each look: what to do, and in `say` what the node must say (only when it differs from in.said).
    Do step(const In& in, uint64_t now, bool& changes, uint16_t& say) {
        changes = false;
        if (!in.truck) return Do::None;
        if (in.truck != truck) {
            *this = Driver{};
            truck = in.truck;
            since = now;
        }
        if (in.tows) {
            towed = true;
            offAt = 0;
            if (!in.trailerOurs) {
                if (in.driven) return Do::LetGo;
                if (askedAt && now - askedAt < kAskMs) return Do::None;
                askedAt = now ? now : 1;
                return in.trailer ? Do::Ask : Do::Share;
            }
            changes = in.trailer && in.trailer != in.said;
            say = in.trailer;
            return Do::None;
        }
        if (!in.said) return Do::None;
        if (!towed && !gaveUp) {
            // It towed for the one who drove it before: the same trailer, on it again.
            if (now - since < kGiveUpMs) {
                if (!in.saidHere) return Do::None;
                if (!in.saidOurs) {
                    if (askedAt && now - askedAt < kAskMs) return Do::None;
                    askedAt = now ? now : 1;
                    return Do::Ask;
                }
                if (hookedAt && now - hookedAt < kHookMs) return Do::None;
                hookedAt = now ? now : 1;
                return Do::Hook;
            }
            gaveUp = true;
        }
        if (!offAt) offAt = now ? now : 1;
        if (now - offAt < kOffMs) return Do::None;
        changes = true;
        say = 0;
        return Do::None;
    }
    // We left the wheel: the next time is a new start.
    void left() { *this = Driver{}; }
};

}  // namespace tow
