// The peds resources make with CreatePed: which resource each belongs to, how many there may be, and the parameters
// of an animation played on one. Plain C++ (scriptpeds_test.cpp runs it without the game); the natives are in vimp.cpp.
//
// A ped goes with its resource: when that stops, or the player leaves the server, its peds are deleted, and one the
// game is still making is deleted as soon as it is there.
#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace scriptpeds {

constexpr size_t kPerResource = 32;  // a resource has at most this many, the ones being made counted
constexpr size_t kInAll = 64;        // and all of them together

// Ref: the game's entity reference (compared with ==).
template <class Ref>
class Registry {
public:
    // The places of peds that are gone (`exists` says no) are free again: a script that deletes its ped says nothing here.
    template <class Exists>
    void prune(Exists exists) {
        for (Slot& s : slots_)
            if (s.ticket && s.made && !exists(s.ref)) s = Slot{};
    }
    // Why `res` may not have another one; null: it may.
    const char* refused(const std::string& res) const {
        size_t own = 0, all = 0;
        for (const Slot& s : slots_) {
            if (!s.ticket) continue;
            ++all;
            own += s.res == res;
        }
        if (own >= kPerResource) return "it has as many as a resource may have";
        return all >= kInAll ? "there are as many as all resources may have" : nullptr;
    }
    // `res` asked for one: it counts from now on.
    bool ask(int ticket, const std::string& res) {
        if (!ticket || refused(res)) return false;
        for (Slot& s : slots_) {
            if (s.ticket) continue;
            s.ticket = ticket;
            s.res = res;
            return true;
        }
        return false;
    }
    // Whether the resource that asked still runs.
    bool wanted(int ticket) const { return find(ticket) != nullptr; }
    // The game made it. False: its resource stopped meanwhile, so the caller deletes it.
    bool made(int ticket, const Ref& ref) {
        Slot* s = const_cast<Slot*>(find(ticket));
        if (!s) return false;
        s->made = true;
        s->ref = ref;
        return true;
    }
    void failed(int ticket) {
        if (Slot* s = const_cast<Slot*>(find(ticket))) *s = Slot{};
    }
    // `res` stopped: its peds, for the caller to delete. The ones being made are no longer wanted.
    std::vector<Ref> stop(const std::string& res) {
        std::vector<Ref> gone;
        for (Slot& s : slots_) {
            if (!s.ticket || s.res != res) continue;
            if (s.made) gone.push_back(s.ref);
            s = Slot{};
        }
        return gone;
    }
    // The place of a ped a resource made (0 to kInAll - 1), or -1: not one of them.
    int slotOf(const Ref& ref) const {
        for (size_t i = 0; i < slots_.size(); ++i)
            if (slots_[i].ticket && slots_[i].made && slots_[i].ref == ref) return static_cast<int>(i);
        return -1;
    }

private:
    struct Slot {
        int ticket = 0;  // 0: free
        bool made = false;
        std::string res;
        Ref ref{};
    };
    const Slot* find(int ticket) const {
        for (const Slot& s : slots_)
            if (ticket && s.ticket == ticket) return &s;
        return nullptr;
    }
    std::array<Slot, kInAll> slots_{};
};

// A heading for SET_ENTITY_HEADING, which takes radians and not a value past a whole turn.
inline float heading(float radians) {
    constexpr float kTurn = 6.28318531f;
    float h = std::fmod(radians, kTurn);
    if (h < 0) h += kTurn;
    return h < kTurn ? h : 0.0f;
}

// PLAY_ENTITY_SCRIPTED_ANIM's parameter block for a clip on the whole body, after play_block in FasterMP's
// mods/sixm/src/anim.rs (traidy2222, GPL-3.0; THIRD_PARTY.md), which saw it work in the game: dictionary +0x08,
// clip +0x0C, 1.0 at +0x18 and +0x1C, duration +0x28 (ms; all ones: until stopped, a clip that does not loop then holds
// its last frame), flags +0x38 (0x4000). Rate +0x14: 0 holds the first frame, as gear.h's pointParams wants; a clip here
// is to play. The game reads the block while the clip plays, so the caller keeps it. The held upper body gesture
// (gear.h, pointParams) is another way to fill it.
constexpr size_t kAnimBlock = 0x200;
// Measured in the game, frame by frame on a row of peds: +0x10 where in the clip it begins (0 to 1), +0x20 and +0x24 the
// seconds it takes to blend in and out (0: the body jumps there in one frame), +0x38 bit 1 repeats the clip and bit 2 keeps
// its last frame (neither: it ends by itself), +0x48 bit 15 leaves the legs to the walk. +0x1C is the part of the body
// (gear.h pointParams). The rest as the game's own scripts fill it.
constexpr uint32_t kAnimLoop = 1, kAnimHold = 2, kAnimUpper = 16;  // TaskPlayAnim's flags (FiveM's), the ones used here
constexpr float kAnimBlend = 0.25f;                                // seconds, when the script says none
struct Anim {
    uint32_t dict = 0, clip = 0;
    int ms = -1;  // -1: until stopped, or until a clip that neither repeats nor holds is over
    uint32_t flags = kAnimLoop;
    float in = kAnimBlend, out = kAnimBlend, start = 0;
};
// FiveM's blend is a speed (8.0: an eighth of a second; its sign says nothing here).
inline float blendSeconds(float speed) {
    const float a = std::fabs(speed);
    return a >= 0.5f ? 1.0f / a : kAnimBlend;  // also none, 0 and not a number
}
inline void animParams(uint8_t* b, const Anim& a) {
    std::memset(b, 0, kAnimBlock);
    auto u32 = [&](size_t off, uint32_t v) { std::memcpy(b + off, &v, 4); };
    auto f = [&](size_t off, float v) { std::memcpy(b + off, &v, 4); };
    const bool upper = (a.flags & kAnimUpper) != 0;
    u32(0x08, a.dict);
    u32(0x0C, a.clip);
    f(0x10, a.start);
    f(0x14, 1.0f);
    f(0x18, 1.0f);
    u32(0x1C, upper ? 0x35B1D869u : 0u);  // joaat("upperbody_filter")
    f(0x20, a.in);
    f(0x24, a.out);
    u32(0x28, a.ms > 0 ? static_cast<uint32_t>(a.ms) : 0xFFFFFFFFu);
    u32(0x38, a.flags & (kAnimLoop | kAnimHold));
    u32(0x40, 1u);
    u32(0x48, upper ? 1u << 15 : 0u);
    f(0x50, -1.0f);
    u32(0x84, 2u);
}

}  // namespace scriptpeds
