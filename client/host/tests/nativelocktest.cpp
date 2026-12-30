// native_lock.h without the game: g++ -std=c++17 -pthread -o nativelocktest client/host/tests/nativelocktest.cpp
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>
#include <vector>
#include "../native_lock.h"

using namespace native_lock;

namespace {
int g_errors = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++g_errors;
}

// A lock laid out as the game's: the owner in the high half of the first word (all ones: free), the depth at +0x10.
struct alignas(16) Lock {
    std::atomic<uint64_t> word{0xFFFFFFFF00000000ull};
    uint64_t pad = 0;
    int32_t depth = 0;
    int32_t spin = 0;
    uint64_t end = 0;
};
static_assert(sizeof(Lock) == kLockBytes, "the game's layout");
thread_local uint32_t t_id = 0;

void enter(void* p) {
    auto& l = *static_cast<Lock*>(p);
    if (l.word.load() >> 32 != t_id) {
        uint64_t open = 0xFFFFFFFF00000000ull;
        while (!l.word.compare_exchange_weak(open, uint64_t(t_id) << 32)) {
            open = 0xFFFFFFFF00000000ull;
            std::this_thread::yield();
        }
    }
    ++l.depth;
}
void leave(void* p) {
    auto& l = *static_cast<Lock*>(p);
    if (--l.depth == 0) l.word = 0xFFFFFFFF00000000ull;
}
bool isFree(const Lock& l) { return l.word.load() >> 32 == 0xFFFFFFFF && l.depth == 0; }

void recovery() {
    t_id = 7;
    Lock l;
    Before b = look(&l);
    enter(&l);  // the native took it and faulted
    check(giveBack(&l, b, enter, leave) == 1 && isFree(l), "a lock the native took is given back");

    b = look(&l);
    enter(&l), enter(&l), enter(&l);
    check(giveBack(&l, b, enter, leave) == 3 && isFree(l), "taken three times deep: all given back");

    b = look(&l);
    check(giveBack(&l, b, enter, leave) == 0 && isFree(l), "a fault before the native took it: nothing to give back");

    enter(&l), enter(&l);  // ours before the call
    b = look(&l);
    enter(&l);
    check(giveBack(&l, b, enter, leave) == 1 && owner(&l) == 7 && count(&l) == 2, "what we held before stays held");
    leave(&l), leave(&l);

    // Another thread holds it when the native faults without it: it keeps it until it leaves.
    std::atomic<bool> held{false}, done{false};
    std::atomic<bool> broken{false};
    std::thread other([&] {
        t_id = 9;
        enter(&l);
        held = true;
        for (int i = 0; i < 50; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
            if (owner(&l) != 9 || done) broken = true;
        }
        leave(&l);
    });
    while (!held) std::this_thread::yield();
    b = look(&l);
    int n = giveBack(&l, b, enter, leave);
    done = true;
    other.join();
    check(n == 0 && !broken && isFree(l), "another thread's lock is never released");
}

std::vector<uint8_t> handler(uint32_t at, uint32_t lock, uint32_t target, uint8_t modrm = 0x3D) {
    std::vector<uint8_t> c = {0x56, 0x57, 0x83, 0x79, 0x10, 0x00, 0x78, 0x40};
    auto rel = [&](uint32_t to) {
        uint32_t d = to - (at + static_cast<uint32_t>(c.size()) + 4);
        for (int i = 0; i < 4; ++i) c.push_back(static_cast<uint8_t>(d >> (8 * i)));
    };
    c.insert(c.end(), {0x48, 0x8D, modrm});
    rel(lock);
    c.insert(c.end(), {0x48, 0x89, 0xF9, 0xE8});
    rel(target);
    c.resize(kHead, 0x90);
    return c;
}

void finding() {
    const uint32_t lock = 0xAA00000, at = 0x4400000;
    auto h = handler(at, lock, kEnterRva);
    check(takenBy(h.data(), h.size(), at, kEnterRva) == lock, "lea rdi, [lock]; mov rcx, rdi; call LOCK_ENTER");
    h = handler(at, lock, kEnterRva, 0x0D);
    check(takenBy(h.data(), h.size(), at, kEnterRva) == lock, "lea rcx, [lock]");
    h = handler(at, lock, kEnterRva + 0x100);
    check(takenBy(h.data(), h.size(), at, kEnterRva) == 0, "a call of something else is no lock");
    check(takenBy(h.data(), 9, at, kEnterRva) == 0, "a handler cut short");

    Vote v;
    for (int i = 0; i < 6; ++i) v.add(lock);
    v.add(0), v.add(0), v.add(0x100);
    check(v.winner() == lock, "the lock most handlers take");
    for (int i = 0; i < 3; ++i) v.add(0x200);
    check(v.winner() == 0, "half of them or fewer: none");
    check(Vote{}.winner() == 0, "no handlers");
}
}  // namespace

int main() {
    recovery();
    finding();
    if (!g_errors) std::puts("nativelocktest: ok");
    return g_errors ? 1 : 0;
}
