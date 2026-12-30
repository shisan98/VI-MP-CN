// roundtrip_test: what the reliable lane's sender (wire.h, RelSend) knows of a long line. An item is sent again until its ACK
// comes, and one that went out twice measures no round trip: where that is longer than the wait it was never known, and one
// that grew past the wait it had made itself was never seen, ten copies of each item. The same test and numbers as
// a_round_trip_longer_than_the_wait_is_seen in proto/src/lib.rs, one item to a datagram and in batches.
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <map>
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

static wire::Item gone() {
    wire::Item it;
    it.kind = wire::ITEM_GONE;
    return it;
}

// The numbers of the items in a REL or a REL_BATCH.
static std::vector<uint32_t> numbersIn(const wire::Writer& w) {
    wire::Reader r{w.b.data() + 3, w.b.size() - 3};
    uint8_t n = 1;
    if (w.b[2] == wire::REL_BATCH) {
        r.get<uint32_t>();
        r.get<uint32_t>();
        n = r.get<uint8_t>();
    }
    std::vector<uint32_t> out;
    for (; n; --n) {
        out.push_back(r.get<uint32_t>());
        r.item();
    }
    CHECK(r.ok);
    return out;
}

struct Line {
    bool batches;
    wire::RelSend out;
    wire::RelRecv in;
    uint64_t now = 1000;
    struct Ack { uint32_t upto, mask; };
    std::multimap<uint64_t, std::vector<uint32_t>> there;  // by when they arrive
    std::multimap<uint64_t, Ack> back;

    explicit Line(bool inBatches) : batches(inBatches) { out.rtoMode = out.fastRetransmit = true; }  // as the game sets them

    // An item every 50 ms for `ms`, over a line this long there and back: how many copies went out of each.
    double run(uint64_t ms, uint64_t trip) {
        uint32_t copies = 0;
        auto send = [&](const wire::Writer& w) {
            const std::vector<uint32_t> seqs = numbersIn(w);
            copies += static_cast<uint32_t>(seqs.size());
            there.emplace(now + trip / 2, seqs);
        };
        for (const uint64_t end = now + ms; now < end; now += 5) {
            for (; !there.empty() && there.begin()->first <= now; there.erase(there.begin()))
                for (uint32_t seq : there.begin()->second) in.onRel(seq, gone(), now);
            for (; !back.empty() && back.begin()->first <= now; back.erase(back.begin()))
                out.onAck(back.begin()->second.upto, back.begin()->second.mask, now);
            if (now % 50 == 0) out.push(gone());
            if (batches) out.dueBatches(now, 64, 1200, 0, 0, send);
            else out.due(now, 64, send);
            if (!in.ackDue) continue;
            in.ackDue = false;
            Ack a{};
            in.ackPair(a.upto, a.mask);
            back.emplace(now + trip / 2, a);
        }
        return copies / static_cast<double>(ms / 50);
    }
};

int main() {
    for (bool batches : {false, true}) {
        Line l(batches);
        CHECK(l.out.roundTrip() < 0);
        CHECK(l.run(5000, 20) < 1.1);
        CHECK(std::lround(l.out.roundTrip()) == 20);
        const double copies = l.run(10'000, 400);
        CHECK(copies < 3.5);
        CHECK(std::lround(l.out.roundTrip()) == 400);
        const double after = l.run(5000, 40);
        CHECK(after < 1.5 && l.out.roundTrip() < 60 && l.out.srtt >= 0);
        std::printf("       %s: %.1f copies of each when the line gets long, %.1f when it is short again\n", batches ? "batches" : "one by one", copies, after);
        for (uint64_t trip : {250, 300, 500}) {  // far from the start
            Line far(batches);
            CHECK(far.run(5000, trip) < 3.5);
            CHECK(std::fabs(far.out.roundTrip() - static_cast<double>(trip)) < 10);
        }
        // An ACK whose time is not given measures nothing.
        Line old(batches);
        old.out.push(gone());
        old.out.due(1000, 1, [](const wire::Writer&) {});
        old.out.onAck(1, 0);
        CHECK(old.out.roundTrip() < 0 && old.out.pending.empty() && old.out.firstSent.empty());
    }
    // The "net:" line's count: only what is new, and a lane begun again on a rejoin counts from 0, not from below it.
    {
        wire::RelSend lane;
        lane.push(gone());
        for (uint64_t now = 1000; now <= 3000; now += 250) lane.due(now, 1, [](const wire::Writer&) {});
        const uint32_t first = lane.resentSince();
        CHECK(first > 0 && first == lane.resent);
        CHECK(lane.resentSince() == 0);
        lane = wire::RelSend{};
        CHECK(lane.resentSince() == 0);
    }
    std::printf("roundtrip_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
