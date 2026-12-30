// grime_test: wet and bloody clothes (grime.h), no game.
#include "grime.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
static void check(bool ok, const char* what) {
    ++g_checks;
    if (!ok) {
        ++g_failed;
        std::printf("FAIL: %s\n", what);
    }
}

int main() {
    using namespace grime;
    check(wetStep(0) == 0 && wetStep(-0.4f) == 0 && wetStep(NAN) == 0, "dry, negative and NaN are step 0");
    check(wetStep(1.0f) == kWetSteps && wetStep(2.5f) == kWetSteps, "soaked and over 1 are the top step");
    check(wetStep(0.5f) == 8 && wetStep(0.02f) == 0, "half wet is step 8; a trace is dry");

    State s{7, true}, r;
    check(read(write(s), r) && r == s, "write/read");
    check(!read(std::vector<uint8_t>{3}, r), "too short: refused");
    check(read(std::vector<uint8_t>{200, 0xFE}, r) && r.wet == kWetSteps && !r.bloody, "out of range wet clamped, other flags ignored");

    Sender snd;
    check(snd.due(State{}, 1000), "the first one goes at once");
    snd.done(State{}, 1000);
    check(!snd.due(State{}, 1200), "unchanged: nothing");
    check(!snd.due(State{3, false}, 1200), "changed but too soon");
    check(snd.due(State{3, false}, 1500), "changed after 500 ms: goes");
    check(snd.due(State{}, 11000), "every 10 s besides");

    check(wetFix(0.0f, 0) == WetDo::None, "dry and dry: nothing");
    check(wetFix(0.5f, 0) == WetDo::Clear, "player dry, copy wet: cleared");
    check(wetFix(0.05f, 0) == WetDo::None, "player dry, copy almost dry: left");
    check(wetFix(0.0f, 15) == WetDo::Set, "player soaked, copy dry: set");
    check(wetFix(0.95f, 15) == WetDo::None, "both nearly soaked: left drying");
    check(wetFix(1.0f, 5) == WetDo::Set, "copy far wetter than its player: set down");

    Blood b;
    check(b.step(false, 1000) == BloodDo::None, "never bloody: nothing");
    b.told(true);
    check(b.step(false, 1000) == BloodDo::Apply, "turns bloody: the pack");
    check(b.step(false, 2000) == BloodDo::None, "not again before 5 s");
    check(b.step(false, 6000) == BloodDo::Apply, "a second try after 5 s");
    check(b.step(false, 20000) == BloodDo::None, "no third try");
    b.told(true);
    check(b.step(false, 30000) == BloodDo::None, "still bloody: no new turn");
    b.told(false);
    check(b.step(true, 31000) == BloodDo::Clear, "washed: the copy's blood goes");
    check(b.step(true, 32000) == BloodDo::None, "cleared once only: a hit seen here keeps its blood");
    b.told(true);
    check(b.step(true, 33000) == BloodDo::None, "bloody again but the copy is already: nothing");
    b.fresh();
    check(b.step(false, 34000) == BloodDo::Apply, "a new copy gets its player's blood again");
    Blood w;
    w.told(false);
    check(w.step(true, 1000) == BloodDo::None, "a copy hit here, its player never bloody: kept");

    // Sweat.
    State sweaty{2, false, false, true, true, 9};
    check(write(sweaty).size() == 3 && read(write(sweaty), r) && r == sweaty, "sweat: write/read");
    check(read(std::vector<uint8_t>{2, kTellsFire}, r) && !r.tellsSweat && !sweatFix(0.9f, r), "an older client's says nothing of it: the copy is left");
    check(read(std::vector<uint8_t>{0, 0, 200}, r) && r.sweat == kWetSteps, "sweat out of range clamped");
    check(sweatFix(0.0f, sweaty) && !sweatFix(0.62f, sweaty) && sweatFix(NAN, sweaty), "set when it is off by more than a step and a half");

    // On fire (W2).
    State burning{0, false, true, true};
    check(read(write(burning), r) && r == burning && r != State{}, "on fire: write/read, and it is a change");
    check(read(std::vector<uint8_t>{0, kBloody}, r) && !r.tellsFire, "an older client does not tell of its fire");
    check(write(State{4, true})[1] == kBloody, "not on fire: the flags an older client sent");
    check(snd.due(State{0, false, true, true}, 1600), "catching fire goes at the next send");
    Fire f;
    check(f.step(true, false, 1000) == FireDo::Light, "its player burns: lit at once");
    check(f.step(true, false, 2000) == FireDo::None, "not lit again before 1.5 s");
    check(f.step(true, true, 2100) == FireDo::None, "burning as its player: left");
    check(f.step(true, false, 2500) == FireDo::Light, "went out here while its player burns: lit again");
    check(f.step(false, true, 2600) == FireDo::PutOut, "its player's fire is out: put out at once");
    check(f.step(false, false, 2700) == FireDo::None, "out: nothing");
    check(f.step(false, true, 5000) == FireDo::None && f.step(false, true, 6400) == FireDo::None, "a fire seen only here is left a while");
    check(f.step(true, true, 6450) == FireDo::None, "and its player says it burns: left");
    check(f.step(false, true, 6500) == FireDo::None, "its player's is out, the fire was not ours: a while again");
    check(f.step(false, true, 8000) == FireDo::PutOut, "then put out");
    f = Fire{};
    check(f.step(true, false, 9000) == FireDo::Light, "a new copy of a burning player is lit");

    std::printf("grime_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
