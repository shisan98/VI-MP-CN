// The lock the game's natives share, given back after a native faults (VI:MP).
//
// Nearly every native handler opens by taking one recursive lock (`lea r, [lock]`, `call LOCK_ENTER`) and leaves it
// at its end. A fault in between, caught around the call, skipped the leave: this thread kept the lock, and every
// other thread that called a native waited for it until the game aborted. That such a fault freezes the game, which
// lock it is and that giving it back is enough were found by Draco (DracoZs) in ViceX; this code is written anew.
//
// Whose lock it is is never guessed from a thread id, which a layer may translate: this thread takes the lock
// itself (at once when it already holds it, else after whoever does), and then leaves it as many times as it takes
// to be back at the depth it had before the call. So another thread's lock is never released.
//
// No Windows and no game in here: tests/nativelocktest.cpp runs it on any system.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <unordered_map>

namespace native_lock {

// Game build 1.0.2.1 (VI:MP's docs/ENGINE-ADDRESSES.md, LOCK_ENTER and LOCK_LEAVE). Used only when the bytes match.
constexpr uint32_t kEnterRva = 0x4B40, kLeaveRva = 0x4D9DAB0;
constexpr uint8_t kEnterBytes[] = {0x41, 0x57, 0x41, 0x56, 0x56, 0x57, 0x55, 0x53, 0x48, 0x83, 0xEC, 0x28};
constexpr uint8_t kLeaveBytes[] = {0x48, 0x8B, 0x01, 0xFF, 0x49, 0x10, 0x75, 0x2A,
                                   0x49, 0xB8, 0x00, 0x00, 0x00, 0x00, 0xFF, 0xFF};
constexpr size_t kHead = 80;         // of a handler: where it takes the lock
constexpr size_t kCountAt = 0x10;    // of the lock: how many times its owner holds it
constexpr size_t kLockBytes = 0x20;

using LockFn = void (*)(void* lock);

inline uint32_t owner(const void* lock) {  // the high half of its first word
    return static_cast<uint32_t>(*static_cast<const volatile uint64_t*>(lock) >> 32);
}
inline int32_t count(const void* lock) {
    return *reinterpret_cast<const volatile int32_t*>(static_cast<const uint8_t*>(lock) + kCountAt);
}

// The lock a handler takes first: `lea r64, [rip+d]` followed within 12 bytes by a call of LOCK_ENTER. `at` is the
// handler's address in the image, as are `enter` and the answer; 0: none.
inline uint32_t takenBy(const uint8_t* code, size_t size, uint32_t at, uint32_t enter) {
    for (size_t i = 0; i + 7 <= size; ++i) {
        if ((code[i] != 0x48 && code[i] != 0x4C) || code[i + 1] != 0x8D || (code[i + 2] & 0xC7) != 0x05) continue;
        int32_t d;
        std::memcpy(&d, code + i + 3, 4);
        for (size_t k = i + 7; k < i + 19 && k + 5 <= size; ++k) {
            if (code[k] != 0xE8) continue;
            int32_t c;
            std::memcpy(&c, code + k + 1, 4);
            if (at + static_cast<uint32_t>(k) + 5 + static_cast<uint32_t>(c) == enter)
                return at + static_cast<uint32_t>(i) + 7 + static_cast<uint32_t>(d);
        }
    }
    return 0;
}

// Which lock the natives share: the one more than half of them take.
struct Vote {
    std::unordered_map<uint32_t, size_t> by;
    size_t handlers = 0, most = 0;
    uint32_t lock = 0;
    void add(uint32_t rva) {
        ++handlers;
        if (!rva) return;
        size_t n = ++by[rva];
        if (n > most) most = n, lock = rva;
    }
    uint32_t winner() const { return most * 2 > handlers ? lock : 0; }
};

struct Before {
    uint32_t owner = 0;
    int32_t count = 0;
};
inline Before look(const void* lock) { return {owner(lock), count(lock)}; }

// After a fault on this thread: the lock back to how it was in `before`. How many times it was left for the native.
inline int giveBack(void* lock, const Before& before, LockFn enter, LockFn leave) {
    enter(lock);
    const uint32_t self = owner(lock);
    const int32_t keep = before.owner == self && before.count > 0 ? before.count : 0;
    int left = 0;
    while (left < 64 && owner(lock) == self && count(lock) > keep) {
        leave(lock);
        ++left;
    }
    return left - 1;  // one was our own
}

}  // namespace native_lock
