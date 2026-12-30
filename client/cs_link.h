// The line between the game (cs.cpp) and the process its client C# runs in (cs_host.cpp): one block of shared memory
// that the two sides own by turns, and an event for each to sleep on. The C# is not trusted, so whoever reads from the
// block copies each number once and checks it before using it.
#pragma once
#include <windows.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace cslink {

constexpr LONG kGame = 0, kHost = 1;
constexpr uint32_t kCall = 1, kReply = 2, kFail = 3, kMore = 4;
constexpr uint32_t kPart = 1u << 20;           // a message goes over in parts of this size
constexpr size_t kMaxMessage = 256u << 20;
constexpr uint32_t kMaxFields = 16;

struct Shared {
    volatile LONG turn;
    volatile LONG asleep[2];
    volatile uint32_t kind;
    volatile uint32_t more;
    volatile uint32_t size;
    uint8_t data[kPart];
};

struct Msg {
    uint32_t kind = 0;
    std::vector<std::string> f;
};

inline const std::string& field(const Msg& m, size_t i) {
    static const std::string none;
    return i < m.f.size() ? m.f[i] : none;
}

struct Line {
    Shared* s = nullptr;
    HANDLE wake[2] = {};     // auto-reset, one per side
    HANDLE peer = nullptr;   // the other side's process, when this side watches it
    LONG me = kGame;

    void give() {
        const LONG to = 1 - me;
        InterlockedExchange(&s->turn, to);
        if (InterlockedCompareExchange(&s->asleep[to], 0, 0)) SetEvent(wake[to]);
    }

    // Waits for this side's turn. `idle` is asked about once a second whether to go on. False: the other side is gone,
    // or `idle` gave up.
    template <typename Idle>
    bool wait(Idle idle) {
        for (int i = 0; i < 2000; ++i) {
            if (s->turn == me) {
                MemoryBarrier();
                return true;
            }
            YieldProcessor();
        }
        const HANDLE on[2] = {wake[me], peer};
        bool there = false;
        InterlockedExchange(&s->asleep[me], 1);
        while (true) {
            there = InterlockedCompareExchange(&s->turn, me, me) == me;
            if (there) break;
            const DWORD r = WaitForMultipleObjects(peer ? 2 : 1, on, FALSE, 1000);
            if (r == WAIT_OBJECT_0) continue;
            if (r != WAIT_TIMEOUT || !idle()) break;
        }
        InterlockedExchange(&s->asleep[me], 0);
        return there;
    }

    template <typename Idle>
    bool send(uint32_t kind, const std::vector<std::string>& f, Idle idle) {
        std::string all;
        size_t total = 4 + 4 * f.size();
        for (const auto& x : f) total += x.size();
        if (f.size() > kMaxFields || total > kMaxMessage) return false;
        all.reserve(total);
        auto number = [&](size_t v) {
            const uint32_t n = static_cast<uint32_t>(v);
            all.append(reinterpret_cast<const char*>(&n), 4);
        };
        number(f.size());
        for (const auto& x : f) number(x.size());
        for (const auto& x : f) all += x;
        for (size_t at = 0;;) {
            const size_t n = all.size() - at < kPart ? all.size() - at : kPart;
            memcpy(s->data, all.data() + at, n);
            at += n;
            s->kind = kind;
            s->size = static_cast<uint32_t>(n);
            s->more = at < all.size() ? 1 : 0;
            give();
            if (at == all.size()) return true;
            if (!wait(idle) || s->kind != kMore) return false;
        }
    }

    // Reads the message of this side's turn. False: it is not a message.
    template <typename Idle>
    bool take(Msg& m, Idle idle) {
        std::string all;
        const uint32_t kind = s->kind;
        while (true) {
            const uint32_t n = s->size, more = s->more;
            if (n > kPart || all.size() + n > kMaxMessage) return false;
            all.append(reinterpret_cast<const char*>(s->data), n);
            if (!more) break;
            s->kind = kMore;
            give();
            if (!wait(idle)) return false;
        }
        uint32_t count = 0;
        if (kind < kCall || kind > kFail || all.size() < 4) return false;
        memcpy(&count, all.data(), 4);
        if (count > kMaxFields || all.size() < 4 + 4 * static_cast<size_t>(count)) return false;
        size_t at = 4 + 4 * static_cast<size_t>(count);
        m.kind = kind;
        m.f.clear();
        for (uint32_t i = 0; i < count; ++i) {
            uint32_t n = 0;
            memcpy(&n, all.data() + 4 + 4 * i, 4);
            if (n > all.size() - at) return false;
            m.f.emplace_back(all, at, n);
            at += n;
        }
        return at == all.size();
    }
};

}
