// nodeversions_test: which version each NODE of ours carries (wire.h, NodeVersions), against the server's rule for taking
// one: newer than the last it has of that same node, in 16 bits (proto/src/lib.rs newer16, server/src/lib.rs on_item).
#include <cstdint>
#include <cstdio>
#include <map>
#include <utility>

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

// The server's side of it.
struct Server {
    std::map<std::pair<uint16_t, uint8_t>, uint16_t> have;
    bool takes(uint16_t net, uint8_t node, uint16_t version) {
        auto [it, first] = have.try_emplace({net, node}, version);
        if (first) return true;
        if (static_cast<int16_t>(static_cast<uint16_t>(version - it->second)) <= 0) return false;
        it->second = version;
        return true;
    }
};

int main() {
    using wire::NODE_APPEARANCE, wire::NODE_HEALTH, wire::NODE_WEAPON;
    constexpr uint16_t kUs = 7, kCar = 300;
    constexpr uint8_t kLook = 24;  // look.h
    wire::NodeVersions versions;
    Server server;
    auto say = [&](uint16_t net, uint8_t node) { return server.takes(net, node, versions.next(net, node)); };

    CHECK(say(kUs, NODE_HEALTH) && say(kUs, NODE_WEAPON) && say(kCar, NODE_APPEARANCE));
    // Hours of looking round and aiming with no health lost, then a fight: each blow and the death arrive.
    for (int quiet : {1, 32'766, 32'768, 40'000, 65'535, 65'536, 100'000}) {
        bool all = true;
        for (int i = 0; i < quiet; ++i) all = say(kUs, i % 3 ? kLook : static_cast<uint8_t>(NODE_WEAPON)) && all;
        CHECK(all);
        for (int blow = 0; blow < 4; ++blow) CHECK(say(kUs, NODE_HEALTH));
        CHECK(say(kCar, NODE_APPEARANCE));
    }
    // A node that goes round its own 16 bits is still newer each time.
    bool round = true;
    for (int i = 0; i < 70'000; ++i) round = say(kUs, NODE_HEALTH) && round;
    CHECK(round);

    std::printf("nodeversions_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
