// No new task order for a remote copy that cannot take one: dead or dying, ragdolling, falling or getting
// up. A missing answer proves nothing, so a condition that cannot be read blocks too (the order waits one frame).
// Ported from sixm (https://github.com/traidy2222/sixm), mods/sixm/src/ped_task_gate.rs, GPL-3.0-or-later,
// Copyright (c) the SixM contributors; changed: written in C++, with a way to let a fall through while a jump plays.
// No game here (taskgate_test.exe); vimp.cpp reads the game's answers (drive()).
#pragma once

namespace taskgate {

enum Cond { DEAD = 0, RAGDOLL, FALLING, GETTING_UP, kConds };
constexpr int kYes = 1, kNo = 0, kUnreadable = -1;

// `ask(cond)` answers kYes, kNo or kUnreadable. Returns why the copy cannot be given an order, or nullptr. The checks
// run in this order and stop at the first that blocks. `fallOk`: a fall is not a reason (a jump is playing).
template <class Ask>
const char* block(Ask ask, bool fallOk = false) {
    static const char* const why[kConds] = {"dead or dying", "ragdoll", "falling", "getting up"};
    for (int c = 0; c < kConds; ++c) {
        if (c == FALLING && fallOk) continue;
        int a = ask(static_cast<Cond>(c));
        if (a == kUnreadable) return "unreadable";
        if (a == kYes) return why[c];
    }
    return nullptr;
}

// A fighting copy may start to get up with nothing that put it down: at one same place in 3 of 4 runs, 3 s after it was let
// go of from a hold (its reaction 0xE99AA567), and then for 3.1 to 4.3 s. Its player ran 2 m off meanwhile, and the next
// blow was not seen (2026-12-23). Its player is on its feet, so it is cut, but only for something to do: its player goes, or
// a blow of theirs is due. The get-ups of our own player, after a ragdoll, took 1.5 s (3.3 at most) and are not looked at.
struct UpCut {
    static constexpr unsigned long long kMs = 300;     // half of those with nothing before them last 120 ms
    static constexpr unsigned long long kAgainMs = 1000;
    static constexpr float kGoesMps = 1.0f;
    unsigned long long since = 0, seenAt = 0, cutAt = 0;
    // Every frame it is getting up. `upright`: it fights and its player is on its feet.
    bool due(bool upright, float playerMps, bool blowDue, unsigned long long now) {
        if (!since || now - seenAt > 100) since = now;
        seenAt = now;
        if (!upright || now - since < kMs || (cutAt && now - cutAt < kAgainMs) || !(blowDue || playerMps >= kGoesMps)) return false;
        cutAt = now;
        return true;
    }
};

}  // namespace taskgate
