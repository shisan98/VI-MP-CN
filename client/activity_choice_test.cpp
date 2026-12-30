#include "activity_choice.h"

#include <cstdio>

int main() {
    using namespace activity_choice;
    int failures = 0;
    const auto check = [&](bool ok, const char* what) {
        if (!ok) { std::fprintf(stderr, "FAILED: %s\n", what); ++failures; }
    };
    constexpr uint32_t a = 0xabc, b = 0x123;
    bool liveA = true;
    int reads = 0, checks = 0;
    uint32_t active = b;
    const auto read = [&] { ++reads; return active; };
    const auto confirm = [&](uint32_t h) { ++checks; return liveA && h == a; };
    check(choose(false, a, read, confirm).hash == 0 && reads == 0 && checks == 0, "idle/loading does not call natives");
    const auto actual = choose(true, a, read, confirm);
    check(actual.hash == b && !actual.usedHint && checks == 0, "active scenario beats the last resource request");
    active = 0;
    const auto fallback = choose(true, a, read, confirm);
    check(fallback.hash == a && fallback.usedHint && checks == 1, "fallback requires exact native confirmation");
    liveA = false;
    check(choose(true, a, read, confirm).hash == 0 && checks == 2, "unknown scenario never repeats a stale request");
    check(!hint(a, false, 11, 10), "ignore requests for another ped");
    check(!hint(a, true, 11, 11), "ignore the hint left from before session reset");
    check(hint(a, true, 12, 11) == a, "accept fresh hints for the same ped");
    check(choose(true, 0, read, confirm).hash == 0 && checks == 2, "no redundant confirmation without hint");
    using Do = HandsUp::Do;
    HandsUp h;
    h.begin(1000);
    check(!h.due(1400) && h.due(1500), "hands up looked at twice a second");
    check(h.step(1500, true) == Do::Keep && h.step(2000, true) == Do::None, "made endless once it runs, one time");
    check(h.step(2500, false) == Do::Start && h.step(3000, true) == Do::Keep, "given again when it ended, endless again");
    int again = 0;
    for (int i = 0; i < 20; ++i) again += h.step(4000 + i * 500, false) == Do::Start;
    check(again == 4 && h.step(20000, false) == Do::GiveUp, "one the game never starts is not asked for ever");
    return failures ? 1 : 0;
}
