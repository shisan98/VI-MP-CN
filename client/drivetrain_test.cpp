// drivetrain_test: a vehicle's engine and gearbox readings (drivetrain.h), no game.
#include <cstdio>
#include <limits>

#include "drivetrain.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

using namespace drivetrain;

static Raw car() {
    Raw r;
    r.slots = 7, r.first = 1, r.reverse = 0, r.gear = 3, r.next = 4;
    const float ratios[] = {3.3f, 3.6f, 2.2f, 1.6f, 1.2f, 1.0f, 0.8f};
    for (int i = 0; i < 7; ++i) r.ratios[i] = ratios[i];
    r.finalDrive = 3.5f, r.clutch = 1.f;
    r.speed = 300.f, r.idle = 90.f, r.limit = 700.f;
    r.drive = 1, r.travel = 1.f;
    r.engines = 1, r.load = 0.5f, r.heat = 88.f, r.combustion = true;
    return r;
}
template <typename F> static bool refused(F change) {
    Raw r = car();
    change(r);
    Readings out;
    return read(r, out) != nullptr;
}

int main() {
    Readings out;
    Raw r = car();
    CHECK(!read(r, out) && out.gear == 3 && out.next == 4 && out.hasReverse && !out.electric && out.turbo == -1);
    CHECK(out.ratios.size() == 6 && out.ratios[0] == 3.6f && out.ratios[5] == 0.8f);
    CHECK(std::fabs(out.rpm - 2864.8f) < 1 && std::fabs(out.maxRpm - 6684.5f) < 1 && out.temperature == 88.f);
    r.gear = 0, r.next = -1;
    CHECK(!read(r, out) && out.gear == -1 && out.next == -1 && out.ratios.size() == 6);

    r = car(), r.first = 0, r.reverse = -1, r.gear = 0, r.next = 0;  // no reverse: slot 0 is first gear
    CHECK(!read(r, out) && out.gear == 1 && !out.hasReverse && out.ratios.size() == 7);
    r = car(), r.engines = 2, r.heat = 180.f, r.combustion = false, r.turbo = 0.4f;
    CHECK(!read(r, out) && out.temperature == 90.f && out.electric && out.turbo == 0.4f);
    r = car(), r.turbo = 9.f;
    CHECK(!read(r, out) && out.turbo == -1);

    const float nan = std::numeric_limits<float>::quiet_NaN();
    CHECK(refused([](Raw& x) { x.slots = 0; }) && refused([](Raw& x) { x.slots = 17; }));
    CHECK(refused([](Raw& x) { x.first = 7; }) && refused([](Raw& x) { x.reverse = 1; }) && refused([](Raw& x) { x.gear = 7; }));
    CHECK(refused([&](Raw& x) { x.ratios[2] = nan; }) && refused([](Raw& x) { x.ratios[6] = 0; }));
    CHECK(refused([](Raw& x) { x.finalDrive = 0; }) && refused([](Raw& x) { x.clutch = 2; }));
    CHECK(refused([&](Raw& x) { x.speed = nan; }) && refused([](Raw& x) { x.limit = 1; }) && refused([](Raw& x) { x.idle = 800; }));
    CHECK(refused([](Raw& x) { x.engines = 0; }) && refused([](Raw& x) { x.heat = 4000; }) && refused([&](Raw& x) { x.load = nan; }));

    CHECK(!clutchRefusal(car(), 0.f) && !clutchRefusal(car(), 1.f) && clutchRefusal(car(), 1.1f) && clutchRefusal(car(), -0.1f));
    CHECK(clutchRefusal(car(), nan) != nullptr);
    for (const int drive : {0, 3, 4, 77}) { r = car(), r.drive = drive; CHECK(clutchRefusal(r, 0.f) != nullptr); }
    r = car(), r.drive = 2;
    CHECK(!clutchRefusal(r, 0.5f));
    r = car(), r.travel = 8.f;
    CHECK(clutchRefusal(r, 0.f) != nullptr);
    r = car(), r.slots = 0;
    CHECK(clutchRefusal(r, 0.f) != nullptr);

    ClutchHold clutch;
    float value = -1.f;
    CHECK(!clutch.holds(0x1000, 0, value) && !clutch.holds(0, 0, value));
    clutch.hold(0x1000, 0.25f, 1000);
    CHECK(clutch.holds(0x1000, 1000, value) && value == 0.25f && clutch.holds(0x1000, 1249, value));
    CHECK(!clutch.holds(0x2000, 1000, value) && !clutch.holds(0, 1000, value) && !clutch.holds(0x1000, 1250, value));
    clutch.hold(0x1000, 0.f, 1200);
    CHECK(clutch.holds(0x1000, 1449, value) && value == 0.f);
    clutch.release(0x2000);
    CHECK(clutch.holds(0x1000, 1300, value));
    clutch.release(0x1000);
    CHECK(!clutch.holds(0x1000, 1300, value));

    ClutchHold watch;
    CHECK(!watch.wheels(0x1000, value) && !watch.wheels(0, value));
    watch.hold(0x1000, 0.f, 0);
    CHECK(!watch.wheels(0x1000, value));  // no physics step yet
    watch.turning(0x1000, 300.f), watch.turning(0x2000, 9.f), watch.turning(0, 9.f);
    CHECK(watch.wheels(0x1000, value) && value == 300.f && !watch.wheels(0x2000, value));
    watch.release(0x1000), watch.turning(0x1000, 310.f);
    CHECK(watch.wheels(0x1000, value) && value == 310.f);
    watch.hold(0x2000, 0.f, 0);
    CHECK(!watch.wheels(0x1000, value) && !watch.wheels(0x2000, value));

    std::printf("drivetrain: %d checks, %d failed\n", checks, failed);
    return failed != 0;
}
