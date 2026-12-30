// alarm_test: which car's alarm sounds, and when (alarm.h), no game.
#include <cstdio>

#include "alarm.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace alarm;

int main() {
    // As every version has sent it.
    CHECK(locOf(0x0123) == 0xA1A00123u);
    CHECK(netOf(0xA1A00123u) == 0x0123);
    CHECK(netOf(0x99990123u) == 0);

    Alarms a;
    a.hear(locOf(7), true, 1000);
    CHECK(a.step(8, false, 1100) == Do::Nothing);  // the car parked beside it
    CHECK(a.step(7, false, 1100) == Do::Start);
    CHECK(a.step(7, false, 1600) == Do::Nothing);  // once
    a.hear(locOf(7), false, 60000);
    CHECK(a.step(7, true, 60100) == Do::Stop);
    a.hear(locOf(7), false, 61000);
    CHECK(a.step(7, false, 61100) == Do::Nothing);  // over by itself

    // Its new owner's game tells it again: it sounds already.
    a.hear(locOf(7), true, 70000);
    CHECK(a.step(7, true, 70100) == Do::Nothing);

    // The copy is made later; too late.
    a.hear(locOf(9), true, 80000);
    a.forget(100000);
    CHECK(a.step(9, false, 80000 + kJoinMs) == Do::Start);
    a.hear(locOf(9), true, 200000);
    CHECK(a.step(9, false, 200001 + kJoinMs) == Do::Nothing);

    // Started and stopped before the copy is made: silent.
    a.hear(locOf(9), true, 300000);
    a.hear(locOf(9), false, 301000);
    CHECK(a.step(9, false, 302000) == Do::Nothing);

    a.hear(locOf(9), true, 400000);
    a.forget(400001 + kJoinMs);
    CHECK(a.told.empty());

    std::printf("alarm_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
