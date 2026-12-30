// playerorder_test: playerorder.h (what a server script tells a player's own game to do). No game, no server.
#include "playerorder.h"

#include <cstdio>

using namespace playerorder;

static int g_fail = 0;
static void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what);
    ++g_fail;
}

static std::string args(const std::string& p) { return std::string("\x91") + static_cast<char>(0xa0 | p.size()) + p; }
static std::string floats(uint8_t what, std::initializer_list<float> v) {
    std::string s(1, static_cast<char>(what));
    for (float f : v) s.append(reinterpret_cast<const char*>(&f), 4);
    return s;
}

int main() {
    auto o = decode(args(floats(kCoords, {1.5f, -2.0f, 30.0f})));
    check(o && o->what == kCoords && o->v[0] == 1.5f && o->v[1] == -2.0f && o->v[2] == 30.0f, "a place");
    check(!decode(args(floats(kCoords, {1.0f, 2.0f}))), "half a place");
    check(!decode(args(floats(kCoords, {1.0f, 2.0f, 9e9f}))), "a place off the map");
    check(!decode(args(floats(kCoords, {1.0f, NAN, 3.0f}))), "a place that is no number");
    o = decode(args(floats(kHeading, {3.0f})));
    check(o && o->v[0] == 3.0f, "a heading");
    o = decode(args(std::string("\x03\x07", 2)));
    check(o && o->what == kFreeze && o->n == 1, "held still");
    o = decode(args(std::string("\x04\x09", 2)));
    check(o && o->what == kStars && o->n == 5, "no more than five stars");
    o = decode(args(std::string("\x04\x02zz", 4)));
    check(o && o->n == 2, "what a newer server adds is passed over");
    std::string car = floats(kCarCoords, {1.0f, 2.0f, 3.0f});
    car.insert(1, std::string("\x34\x12", 2));
    o = decode(args(car));
    check(o && o->what == kCarCoords && o->net == 0x1234 && o->v[0] == 1.0f && o->v[2] == 3.0f, "a vehicle's place");
    check(!decode(args(car.substr(0, 13))) && !decode(args(car.substr(0, 2))), "half a vehicle's place");
    car = floats(kCarHeading, {3.0f});
    car.insert(1, std::string("\x34\x12", 2));
    o = decode(args(car));
    check(o && o->net == 0x1234 && o->v[0] == 3.0f, "a vehicle's heading");
    CarHold held;
    held.until = 1500;
    check(!held.over(true, 10.0f, 1000) && held.over(true, 10.0f, 1500), "a moved vehicle held while the ground loads");
    check(!held.over(true, 900.0f, 9000) && held.over(true, 100.0f, 9000), "and until we are near it");
    check(held.over(false, 900.0f, 100), "or it is not ours any more");
    check(!decode(args(std::string("\x7f\x01", 2))), "an order it does not know");
    o = decode(args(std::string("\x07\x78\x56\x34\x12\x2c\x01", 7)));
    check(o && o->what == kGive && o->item == 0x12345678 && o->n == 300, "a weapon given, with its rounds");
    o = decode(args(std::string("\x07\x78\x56\x34\x12\xff\xff", 7)));
    check(o && o->n == kMaxRounds, "no more rounds than that");
    check(!decode(args(std::string("\x07\x78\x56\x34\x12\x2c", 6))), "half a weapon");
    check(!decode(args(std::string("\x07\0\0\0\0\x2c\x01", 7))), "no weapon given");
    o = decode(args(std::string("\x08\0\0\0\0", 5)));
    check(o && o->what == kTake && o->item == 0, "every weapon taken");
    check(!decode(args(std::string("\x08\x01", 2))), "half a weapon taken");
    o = decode(args(std::string("\x09\xff", 2)));
    check(o && o->what == kArmour && o->n == 100, "no more armour than full");

    Weapons w;
    Order give, take;
    give.what = kGive, give.item = 5, take.what = kTake;
    const auto yes = [] { return true; };
    const auto no = [] { return false; };
    check(w.step(yes, 0).empty(), "no weapon asked");
    w.ask(take, 100), w.ask(give, 100);
    check(w.step(no, 100).empty() && w.step(yes, 200).empty(), "they wait for the player, not asked every frame");
    const auto now = w.step(yes, 600);
    check(now.size() == 2 && now[0].what == kTake && now[1].item == 5 && w.step(yes, 1200).empty(), "then done once, in order");
    w.ask(give, 2000);
    check(w.step(no, 2000 + kWeaponsForMs).empty() && w.waiting.empty(), "given up after a while");
    for (size_t i = 0; i < kMaxWeapons; ++i) w.ask(give, 0);
    check(!w.ask(give, 0), "and never more than that many");
    check(!decode("") && !decode("\x91") && !decode(args("")), "nothing");
    check(!decode("\x91\xa5" "ab"), "a string cut short");
    check(decode(std::string("\x91\xc4\x02\x04\x01", 5)).has_value(), "bytes instead of text");

    Stars s;
    check(s.step(3, 0) == Stars::kNothing, "no stars asked");
    s.ask(3, 1000);
    check(s.step(0, 1000) == Stars::kRaise && s.step(0, 1100) == Stars::kNothing, "raised, and not every frame");
    check(s.step(3, 1200) == Stars::kNothing && s.want < 0 && s.step(0, 2000) == Stars::kNothing, "and left alone after it");
    s.ask(1, 5000);
    check(s.step(4, 5000) == Stars::kClear && s.step(0, 5500) == Stars::kRaise && s.step(1, 5600) == Stars::kNothing, "down is a clear and a raise");
    s.ask(0, 7000);
    check(s.step(2, 7000) == Stars::kClear && s.step(2, 7500) == Stars::kClear, "asked again while they stay");
    check(s.step(2, 12000) == Stars::kNothing && s.want < 0, "and given up");

    Hold h;
    check(h.step(0) == -1, "free at first");
    h.groundUntil = 1500;
    check(h.step(10) == 1 && h.step(20) == -1 && h.step(1500) == 0, "held for the ground, and free after it");
    h.asked = true, h.groundUntil = 3000;
    check(h.step(2000) == 1 && h.step(3100) == -1, "a script's hold lasts longer than the ground's");
    check(h.step(3200, true) == 1, "a new body is held too");
    h.asked = false;
    check(h.step(3300) == 0 && h.step(3400, true) == -1, "until it lets go");

    if (!g_fail) std::printf("playerorder_test: ok\n");
    return g_fail ? 1 : 0;
}
