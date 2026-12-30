// Our player while our game stands still: pure decisions, no game calls, so standin_test.exe can check them without the
// game. vimp.cpp feeds it and sends what it gives.
//
// Our poses are sent by the pass that runs inside the game. When the game stops (loading, the window lost, a stall) the
// pass stops with it: players' logs of 0.3.8 hold stops of 5 to 125 s. The ping goes from a thread of its own, so the
// server keeps us, but the others get no pose, and after 5 s without one they take our copy away. So that thread also
// says our last poses again, standing still, until the pass runs: our own and those of the vehicles, the people and the
// traffic we send.
//
// Only while the pass itself stands. When it runs and sends no pose (no ped yet, we left the server), none is said.
#pragma once
#include <cstdint>
#include <iterator>
#include <map>
#include <mutex>

#include "wire.h"

namespace standin {

constexpr uint64_t kStoodMs = 1500;  // the pass has not run for this long: it stands (the others wait 5000)
constexpr uint64_t kFreshMs = 1000;  // a pose older than this when the pass last ran was no longer being sent
constexpr uint64_t kCrowdFreshMs = 2500;  // of a person or a traffic car, which are sent less often
constexpr size_t kPruneAt = 256;         // so many kept: those not sent for a while are let go
constexpr uint8_t kGait = 3;         // walking, running or sprinting, in the pose's flags

struct Kept {
    wire::Pose pose;
    uint32_t t = 0;       // the shared clock when it was sent
    uint64_t sentAt = 0;  // and ours
    bool hasEpoch = false;
    uint16_t epoch = 0;  // a vehicle's
    uint64_t fresh = kFreshMs;
};

// What one stop came to, for the log.
struct Stood {
    uint64_t ms = 0;
    int sent = 0;
};

class Keeper {
public:
    // Our pass runs now, as player `id` (-1: in no server). First thing in it: from here on nothing more is said from the
    // other thread. The stop that ended, if one did and poses were said in it.
    Stood pass(uint64_t now, int id) {
        std::lock_guard<std::mutex> hold(lock_);
        Stood s;
        if (sent_) s = {now - lastPass_, sent_};
        sent_ = 0;
        lastPass_ = now;
        if (id != id_ || id < 0) kept_.clear();
        id_ = id;
        return s;
    }

    void sent(uint16_t net, const Kept& k) {
        std::lock_guard<std::mutex> hold(lock_);
        kept_[net] = k;
        if (kept_.size() <= kPruneAt) return;
        for (auto it = kept_.begin(); it != kept_.end();) it = it->second.sentAt + kCrowdFreshMs < k.sentAt ? kept_.erase(it) : std::next(it);
    }

    // We left the server.
    void clear() {
        std::lock_guard<std::mutex> hold(lock_);
        kept_.clear();
    }

    // From the other thread. While the pass stands: send(net, pose as it is said now) for each. It is called with the
    // lock held, so the pass cannot start again in the middle of it.
    template <class Send>
    void step(uint64_t now, Send send) {
        std::lock_guard<std::mutex> hold(lock_);
        if (!lastPass_ || now < lastPass_ + kStoodMs) return;
        for (const auto& [net, k] : kept_) {
            if (lastPass_ > k.sentAt + k.fresh) continue;
            Kept still = k;
            still.t = k.t + static_cast<uint32_t>(now - k.sentAt);
            for (float& v : still.pose.vel) v = 0;
            for (float& v : still.pose.spin) v = 0;
            still.pose.flags &= static_cast<uint8_t>(~kGait);
            send(net, still);
            ++sent_;
        }
    }

private:
    std::mutex lock_;
    std::map<uint16_t, Kept> kept_;
    uint64_t lastPass_ = 0;
    int id_ = -1, sent_ = 0;
};

}  // namespace standin
