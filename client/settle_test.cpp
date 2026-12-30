// settle_test: a copy that walks to where its player stands gets there and stays (settle.h), no game.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "settle.h"

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                               \
    do {                                                       \
        ++g_checks;                                            \
        if (!(c)) {                                            \
            ++g_failed;                                        \
            std::printf("FAILED line %d: %s\n", __LINE__, #c); \
        }                                                      \
    } while (0)

static float wrap(float a) { return std::remainder(a, 6.2831853f); }

struct Seen {
    float last = 0;      // how far off at the end
    float roam = 0;      // the furthest it was after it had been within 0.6 m
    float path = 0;      // how far it walked after that
    float turned = 0;    // how far from its player's heading at the end
};

// A player who stands at 0,0 facing `faces` and a copy `from` m away. The ped is as the log has it: under an order it turns
// towards its goal and walks the way it faces, 1.4 m/s; it ends the order within 0.1 m of the goal. `rule`: with settle.h.
static Seen walkTo(float from, float bearing, float faces, bool rule, uint32_t frameMs) {
    float x = from * std::cos(bearing), y = from * std::sin(bearing), h = wrap(bearing + 3.1415927f), v = 0;
    bool order = false, standing = false, reached = false;
    uint64_t orderAt = 0, stillTo = 0;
    settle::Settle s;
    Seen r;
    const float dt = static_cast<float>(frameMs) / 1000.0f;
    for (uint64_t now = 1000; now < 13000; now += frameMs) {
        float off = std::hypot(x, y);
        if (off > 0.6f) {  // follow.h: an order to the spot, not repeated within 1.3 s
            standing = false;
            s.end();
            if (!order || now - orderAt > 1300) order = true, orderAt = now;
        } else if (!standing) {
            standing = reached = true;
            if (rule && order) s.begin(off, now);
        }
        if (rule && s.stops(off, v, now)) order = false, stillTo = now + 100;
        // The game's part.
        const bool walks = order && now >= stillTo;
        if (walks) {
            const float d = wrap(std::atan2(-y, -x) - h), most = 6.0f * dt;
            h = wrap(h + std::max(-most, std::min(most, d)));
        }
        v += ((walks ? 1.4f : 0.0f) - v) * std::min(1.0f, dt * 8.0f);
        // Ours: one that stands is turned (9.4 rad/s), unless it is still on its way.
        if (standing && !s.on) {
            const float d = wrap(faces - h), most = 9.4f * dt;
            h = wrap(h + std::max(-most, std::min(most, d)));
        }
        x += std::cos(h) * v * dt, y += std::sin(h) * v * dt;
        off = std::hypot(x, y);
        if (order && off < 0.1f) order = false;
        if (reached) r.roam = std::max(r.roam, off), r.path += v * dt;
        r.last = off;
        r.turned = std::fabs(wrap(faces - h));
    }
    return r;
}

int main() {
    // The rules one by one.
    {
        settle::Settle s;
        CHECK(!s.on && !s.stops(0.1f, 1.4f, 1000));
        s.begin(0.6f, 1000);
        CHECK(s.on && !s.stops(0.55f, 1.4f, 1016) && !s.stops(0.4f, 1.4f, 1120));
        CHECK(s.stops(0.29f, 1.4f, 1200) && !s.on);
        CHECK(!s.stops(0.29f, 1.4f, 1216));  // once
        s.begin(0.6f, 2000);
        CHECK(!s.stops(0.45f, 1.4f, 2100) && !s.stops(0.49f, 1.4f, 2130) && s.stops(0.51f, 1.4f, 2150));  // it goes past
        s.begin(0.5f, 3000);
        CHECK(!s.stops(0.5f, 0.0f, 3500) && s.stops(0.5f, 0.0f, 3600));  // its order never set it off
        s.begin(0.5f, 4000);
        bool out = false;
        uint64_t t = 4000;
        while (!out && t < 9000) out = s.stops(0.5f, 1.0f, t += 16);  // against something
        CHECK(out && t - 4000 >= settle::kMostMs && t - 4000 < settle::kMostMs + 32);
        s.begin(0.5f, 5000);
        s.end();
        CHECK(!s.on && !s.stops(0.1f, 0.0f, 5016));
        s.begin(0.5f, 6000);
        CHECK(s.stops(NAN, 0.0f, 6016));
        CHECK(settle::aimWalkAgain(false, 0, 0) && settle::aimWalkAgain(true, 1300, 0) && settle::aimWalkAgain(true, 200, 0.31f) && settle::aimWalkAgain(true, 200, NAN));
        CHECK(!settle::aimWalkAgain(true, 200, 0) && !settle::aimWalkAgain(true, 1299, 0.29f));
    }
    // A copy that comes from every side to a player who faces every way, at 25 to 100 frames a second.
    int n = 0, roamed = 0;
    float worst = 0, worstEnd = 0, walkedBefore = 0;
    for (uint32_t frame : {10u, 16u, 27u, 40u})
        for (float from : {0.8f, 1.5f, 2.6f})
            for (int b = 0; b < 8; ++b)
                for (int f = 0; f < 8; ++f) {
                    const float bear = static_cast<float>(b) * 0.7853982f, face = static_cast<float>(f) * 0.7853982f + 0.2f;
                    const Seen before = walkTo(from, bear, face, false, frame), now = walkTo(from, bear, face, true, frame);
                    ++n;
                    if (before.roam > 0.65f) ++roamed;
                    walkedBefore = std::max(walkedBefore, before.path);
                    worst = std::max(worst, now.path);
                    worstEnd = std::max(worstEnd, now.last);
                    CHECK(now.roam < 0.65f);
                    CHECK(now.last < 0.35f);
                    CHECK(now.path < 1.0f);
                    CHECK(now.turned < 0.05f);
                }
    CHECK(roamed > n / 2);  // the fault, as in the log
    std::printf("settle_test: %d copies; before: %d went off again, up to %.1f m walked in 12 s; now none, %.2f m at most, %.2f m off at the end\n", n, roamed,
                walkedBefore, worst, worstEnd);
    std::printf("settle_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
