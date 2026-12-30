// syncrates.h: how many times a second each kind of sync data goes out, as the server says.
//
// The server decides; its players follow, and have no setting for any of it. All are replicated convars (setr in
// server.cfg; the server replicates them even when written with set). Each has its own convar; vimp_sync_hz sets
// every one that has none of its own at once, each within its own range:
//
//   setr vimp_sync_hz N        all of the below at once (each kept within its range)
//   (no convar)                our pose, and the car we drive goes with it      fixed at 30 (since 0.3.3; 20 before)
//   setr vimp_npc_rate N       each person (NPC) we share                        1..60,  default 10
//   setr vimp_traffic_hz N     each moving traffic car we share                  1..60,  default 10 (parked: 1)
//   setr vimp_aim_hz N         our aim point while aiming                        1..60,  default 10 (5 before #320)
//   setr vimp_controls_hz N    our car's steering, throttle and brake            1..60,  default 10
//   setr vimp_motion_hz N      at most this many changes of our motion a second  1..60,  default 10
//
// Never more than one a frame: a game at 60 fps sends 60 of each even when the server asks 128. Poses go
// unreliably (a lost one is not sent again); aim, controls and motion are nodes, sent reliably, so they stop at
// 60: above that each lost one is sent again for nothing, the next one already on its way.
//
// No game here: syncrates_test.cpp runs it.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <functional>
#include <string>

namespace syncrates {

enum Kind { kPose, kNpc, kTraffic, kAim, kControls, kMotion, kKinds };

struct Spec {
    const char* convar;
    int lo, hi, def;  // def 0: the caller's own default (npcsync.h's kShareRate)
};

inline const Spec& spec(int k) {
    static const Spec specs[kKinds] = {
        {"vimp_pose_hz", 30, 30, 30},    {"vimp_npc_rate", 1, 60, 0},    {"vimp_traffic_hz", 1, 60, 10},
        {"vimp_aim_hz", 1, 60, 10},       {"vimp_controls_hz", 1, 60, 10}, {"vimp_motion_hz", 1, 60, 10},
    };
    return specs[k >= 0 && k < kKinds ? k : 0];
}

// A whole number from a convar's text; -1 when it holds none.
inline int number(const std::string& v) {
    if (v.empty()) return -1;
    char* end = nullptr;
    long n = std::strtol(v.c_str(), &end, 10);
    if (end == v.c_str() || n <= 0) return -1;
    return n > 100000 ? 100000 : static_cast<int>(n);
}

struct Rates {
    int hz[kKinds] = {};       // what each goes at; 0: the caller's own default (spec(k).def is 0)
    bool server[kKinds] = {};  // set by the server (its own convar or vimp_sync_hz), not the default

    // Milliseconds between two, at least 1; `own` is the caller's default for a kind whose def is 0.
    double everyMs(int k, int own = 10) const {
        int h = hz[k] > 0 ? hz[k] : own > 0 ? own : 10;
        return 1000.0 / h;
    }
    bool operator==(const Rates& o) const {
        for (int k = 0; k < kKinds; ++k)
            if (hz[k] != o.hz[k] || server[k] != o.server[k]) return false;
        return true;
    }
    bool operator!=(const Rates& o) const { return !(*this == o); }
};

inline int clampTo(int v, const Spec& s) { return v < s.lo ? s.lo : v > s.hi ? s.hi : v; }

// The rates from the server's convars (`get` gives a replicated convar's text, empty when the server sets none).
inline Rates read(const std::function<std::string(const char*)>& get) {
    Rates r;
    int all = number(get("vimp_sync_hz"));
    for (int k = 0; k < kKinds; ++k) {
        const Spec& s = spec(k);
        if (s.lo == s.hi) {  // fixed (our pose: 30 a second measured best, docs/NETBENCH.md): the server's say is ignored
            r.hz[k] = s.def;
            continue;
        }
        int own = number(get(s.convar));
        int v = own > 0 ? own : all;
        if (v > 0) {
            r.hz[k] = clampTo(v, s);
            r.server[k] = true;
        } else {
            r.hz[k] = s.def;
        }
    }
    return r;
}

// Whether one is due at `now`: every `every` ms on average whatever the frame rate (60 fps and 60 Hz: each
// frame, not every other one when a frame comes a little early), at most one a call. Moves `next` on when it is.
inline bool due(double& next, uint64_t now, double every) {
    double t = static_cast<double>(now);
    if (t < next) return false;
    next = next + every > t + every / 2 ? next + every : t + every / 2;
    return true;
}

// For the log: "npc 60, traffic 60, ..." (the ones the server set).
inline std::string list(const Rates& r) {
    static const char* const names[kKinds] = {"pose", "npc", "traffic", "aim", "controls", "motion"};
    std::string out;
    for (int k = 0; k < kKinds; ++k) {
        if (!r.server[k]) continue;
        if (!out.empty()) out += ", ";
        out += names[k];
        out += ' ';
        out += std::to_string(r.hz[k]);
    }
    return out;
}

// When our pose goes, a whole number of frames after the last: at 38 fps thirty a second came to 26, 26 and 52 ms apart,
// and who sees us waits for the longest (seen between two games, 2026-12-26). So the frames are counted, never fewer than
// it takes to keep the longest wait as short as it was: every frame up to 49 fps, every second one to 80...
class Pace {
public:
    // Called once a frame, at `now` ms. True: it goes now.
    bool due(uint64_t now, double everyMs) {
        const double took = last_ && now > last_ ? static_cast<double>(now - last_) : 0;
        if (took > 0 && took < 250) frame_ = frame_ > 0 ? frame_ + (took - frame_) * 0.1 : took;
        last_ = now;
        ++frames_;
        if (frames_ < frames(everyMs, frame_) && static_cast<double>(now - sent_) < everyMs * 1.5) return false;
        frames_ = 0;
        sent_ = now;
        return true;
    }
    // How many frames of `frameMs` make one of `everyMs`.
    static int frames(double everyMs, double frameMs) {
        return frameMs > 0 && frameMs < everyMs ? static_cast<int>(everyMs / frameMs + 0.35) : 1;
    }

private:
    uint64_t last_ = 0, sent_ = 0;
    double frame_ = 0;
    int frames_ = 0;
};

}  // namespace syncrates
