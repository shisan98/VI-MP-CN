// rejoin_test: a game joins again on the same socket after 8 s without news, and what the server sent for the session before
// still comes: before the WELCOME and, on an uneven line, a little after it. None of it may get into the new session's lanes
// (wire.h, SessionTokens). `Game` does with each datagram what onDatagram in vimp.cpp does.
#include <cstdint>
#include <cstdio>
#include <vector>

#include "wire.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                                  \
    do {                                                                          \
        ++g_checks;                                                               \
        if (!(c)) {                                                               \
            ++g_failed;                                                           \
            std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #c);            \
        }                                                                         \
    } while (0)

struct Game {
    wire::SessionTokens tokens;
    uint32_t ours = 0;
    wire::RelRecv in;
    wire::RelSend out;
    std::vector<int> got;
    void rejoin() {
        tokens.rejoin();
        ours = 0;
        in = wire::RelRecv{};
        out = wire::RelSend{};
        got.clear();
    }
    void welcome(uint64_t now) {
        ours = 0;
        tokens.welcomed = now;
    }
    // One of the server's: an item of its lane, and which of ours it has. The first item of a session tells its token.
    bool datagram(uint32_t token, uint32_t seq, int what, uint32_t ackUpto, uint64_t now) {
        if (!tokens.takes(token, ours, now)) return false;
        out.onAck(ackUpto, 0, now);
        wire::Item it;
        it.version = static_cast<uint16_t>(what);
        for (const wire::Item& i : in.onRel(seq, it, now)) {
            got.push_back(i.version);
            if (i.version == 1) ours = token;
        }
        return true;
    }
};

constexpr uint32_t kFirst = 0xAB, kSecond = 0xCD;
constexpr int kOld = 1000;  // what the items of the session before carry

// 30 items of the session before; then the game joins again and has its WELCOME at 20'000.
static Game joinedAgain(const std::vector<uint64_t>& late) {
    Game g;
    g.welcome(1000);
    for (int i = 1; i <= 30; ++i) CHECK(g.datagram(kFirst, i, i, 0, 1000 + i));
    CHECK(g.got.size() == 30 && g.ours == kFirst);
    g.rejoin();
    size_t k = 0;
    for (; k < late.size() && late[k] < 20'000; ++k) g.datagram(kFirst, 31 - 5 * static_cast<int>(k % 6), kOld, 500, late[k]);
    g.welcome(20'000);
    for (uint32_t i = 0; i < 10; ++i) g.out.push(wire::Item{});  // what the game says at once: its name, that it takes hits...
    for (; k < late.size(); ++k) g.datagram(kFirst, 31 - 5 * static_cast<int>(k % 6), kOld, 500, late[k]);
    return g;
}

static void nothingOfTheSessionBefore() {
    std::vector<uint64_t> late;
    for (uint64_t t = 19'000; t < 20'300; t += 33) late.push_back(t);
    Game g = joinedAgain(late);
    CHECK(g.out.pending.size() == 10);  // the server has none of it yet
    for (int i = 1; i <= 40; ++i) g.datagram(kSecond, i, i, 0, 20'300 + 10 * i);
    CHECK(g.got.size() == 40 && g.ours == kSecond);
    for (size_t i = 0; i < g.got.size(); ++i) CHECK(g.got[i] == static_cast<int>(i) + 1);
    g.datagram(kFirst, 41, kOld, 500, 21'000);  // later still: it has its own token now
    CHECK(g.got.size() == 40 && g.out.pending.size() == 10);
}

// The server itself was started again and gives this game the token it had before. It sends each item again until it is taken.
static void theSameTokenAgain() {
    Game g = joinedAgain({19'000, 19'500, 20'020});
    uint64_t t = 20'050;
    for (; t < 30'000 && g.got.size() < 20; t += 100)
        for (int i = 1; i <= 20; ++i) g.datagram(kFirst, i, i, 0, t);
    CHECK(g.got.size() == 20 && g.ours == kFirst && t <= 20'000 + wire::SessionTokens::kLateMs + 200);
}

int main() {
    nothingOfTheSessionBefore();
    theSameTokenAgain();
    // Twice in a row with nothing in a token in between: still the last one that was seen.
    wire::SessionTokens s;
    CHECK(s.takes(kFirst, 0, 100));
    s.rejoin();
    s.rejoin();
    CHECK(!s.takes(kFirst, 0, 200) && s.takes(kSecond, 0, 200) && !s.takes(kFirst, kSecond, 9'000));
    std::printf("rejoin_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
