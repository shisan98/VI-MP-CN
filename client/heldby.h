// A player a script attached to someone or something (I4): carried on a shoulder, led by the arm, hidden in a car's
// trunk (`AttachEntityToEntity(PlayerPedId(), ...)`). It was attached in its own game only: the others drew it from its
// poses, a little in the past, so it trailed behind who carried it and was pushed about by them. Now its game says what
// holds it and how, node HELD on the player, and the others attach its copy to theirs of that, with the same arguments.
// No game here: heldbysync.h reads and attaches the peds, heldby_test.exe checks this. docs/PROTOCOL.md, node 33.
#pragma once
#include <map>
#include "propshare.h"

namespace heldby {

using propshare::Held;
constexpr uint8_t NODE_HELD = 33;
constexpr size_t kBody = 32;
constexpr uint32_t kLookMs = 100;   // ours is looked at, and told when it changed, this often
constexpr uint32_t kCheckMs = 500;  // whether a copy is still on it
constexpr uint32_t kTryMs = 2000;   // one the game would not attach is tried again this much later
constexpr float kFar = 40.f;        // metres from what holds it: more is no holding
constexpr uint8_t kSolid = 4;       // the third boolean: as in FiveM, the two still bump into each other

inline std::vector<uint8_t> write(const Held& h) {
    std::vector<uint8_t> b(h.net ? kBody : 2);
    std::memcpy(b.data(), &h.net, 2);
    if (!h.net) return b;
    std::memcpy(b.data() + 2, &h.bone, 4);
    std::memcpy(b.data() + 6, h.off, 12);
    std::memcpy(b.data() + 18, h.rot, 12);
    b[30] = h.bits;
    b[31] = h.order;
    return b;
}
inline bool sane(const Held& h) {
    if (!h.finite()) return false;
    for (float c : h.off)
        if (std::fabs(c) > kFar) return false;
    return true;
}
// false: not a HELD node. Bytes after it, from a newer sender, are ignored.
inline bool read(const std::vector<uint8_t>& b, Held& h) {
    h = Held{};
    if (b.size() < 2) return false;
    uint16_t net = 0;
    std::memcpy(&net, b.data(), 2);
    if (!net) return true;
    if (b.size() < kBody) return false;
    std::memcpy(&h.bone, b.data() + 2, 4);
    std::memcpy(h.off, b.data() + 6, 12);
    std::memcpy(h.rot, b.data() + 18, 12);
    h.bits = b[30];
    h.order = b[31];
    if (!sane(h)) return false;
    h.net = net;
    return true;
}

// What our game said last; `now` is what holds us at this look (net 0: nothing the others have).
struct Ours {
    Held said;
    bool step(const Held& now) {
        const Held next = now.net && sane(now) ? now : Held{};
        if (next == said) return false;
        said = next;
        return true;
    }
};

// Whether putting `who` on `on` would close a ring (each holds the other, or through a third): the game must never be
// asked for one. `holds`: what holds each player, by network id.
inline bool rings(const std::map<uint16_t, uint16_t>& holds, uint16_t who, uint16_t on) {
    for (size_t i = 0; i <= holds.size(); ++i) {
        if (on == who) return true;
        auto it = holds.find(on);
        if (it == holds.end() || !it->second) return false;
        on = it->second;
    }
    return true;  // a ring of others
}

}  // namespace heldby
