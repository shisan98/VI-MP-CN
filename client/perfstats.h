// perfstats.h: the numbers behind the performance strip (cl_drawperf) and the graphs (perfgraph, netgraph) without the
// game: the last minute of each, and the packets lost. perf.h draws them; concore_test.cpp checks this part.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>

namespace perfstats {

inline constexpr uint64_t kStepMs = 500;  // one reading, as often as FiveM's strip takes one
inline constexpr size_t kReadings = 120;  // a minute of them

// The last readings of one number, oldest first. A negative one: nothing measured then (a gap in the graph).
struct Series {
    std::deque<float> v;
    void push(float x) {
        v.push_back(std::isfinite(x) ? x : -1.0f);
        while (v.size() > kReadings) v.pop_front();
    }
    float last() const { return v.empty() ? -1.0f : v.back(); }
    float peak() const {
        float m = -1;
        for (float x : v) m = std::max(m, x);
        return m;
    }
};

// The top of a graph that has no fixed one: 1, 2 or 5 times a power of ten over the highest reading, so that it does
// not move with every reading.
inline float ceiling(float peak, float least) {
    const float top = std::max(std::max(peak, least), 1e-3f);
    const float p = std::pow(10.0f, std::floor(std::log10(top)));
    for (float m : {1.0f, 2.0f, 5.0f})
        if (top <= m * p * 1.0001f) return m * p;
    return 10 * p;
}

// Pings sent and answered: the round trip now, how much it varies, and the share that got no answer. An answer waits for
// the game's next frame before it is read, so the round trip is the best of the last answers (as the status bar's).
// A ping lost on the way there and one whose answer was lost look the same here, so this is the loss of the round trip.
struct Pings {
    static constexpr uint64_t kWindowMs = 20000;  // the loss is of the pings of this long
    static constexpr uint64_t kWaitMs = 2000;     // one not answered by then is lost (counted back if it still comes)
    struct Ping {
        uint64_t sent;
        bool extra, answered;
    };
    std::deque<Ping> pings;
    std::deque<int> last;  // the last answers' round trips
    int rtt = -1;
    float jitter = -1;

    void reset() {
        pings.clear();
        last.clear();
        rtt = -1;
        jitter = -1;
    }
    // `extra`: sent only to measure (more often while something shows it), not for the clock.
    void sent(uint64_t now, bool extra) {
        pings.push_back({now, extra, false});
        while (pings.size() > 512 || now - pings.front().sent > kWindowMs + kWaitMs) pings.pop_front();
    }
    // The answer to the ping sent at `t`. True when the clock may use it: not for an extra one.
    bool answered(uint64_t t, uint64_t now) {
        for (Ping& p : pings) {
            if (p.sent != t || p.answered) continue;
            p.answered = true;
            last.push_back(now > t ? static_cast<int>(now - t) : 0);  // `now` is the frame's start: a ping can be newer
            if (last.size() > 5) last.pop_front();
            const int r = *std::min_element(last.begin(), last.end());
            if (rtt >= 0) {
                const float d = static_cast<float>(std::abs(r - rtt));
                jitter = jitter < 0 ? d : jitter + (d - jitter) / 8;
            }
            rtt = r;
            return !p.extra;
        }
        return true;
    }
    // Percent lost, -1 until there are 5 pings old enough to tell.
    float loss(uint64_t now) const {
        int n = 0, lost = 0;
        for (const Ping& p : pings) {
            const uint64_t age = now > p.sent ? now - p.sent : 0;
            if (age > kWindowMs + kWaitMs || (!p.answered && age < kWaitMs)) continue;
            ++n;
            if (!p.answered) ++lost;
        }
        return n < 5 ? -1.0f : 100.0f * static_cast<float>(lost) / static_cast<float>(n);
    }
};

// "61%", "-" for one not measured.
inline std::string say(float v, const char* fmt) {
    if (v < 0) return "-";
    char b[48];
    std::snprintf(b, sizeof b, fmt, static_cast<double>(v));
    return b;
}

}  // namespace perfstats
