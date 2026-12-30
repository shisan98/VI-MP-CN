// gameevents.h with no game: which losses become gameEventTriggered, whose they are, and how they are packed.
#include "gameevents.h"

#include <cstdio>

using namespace gevents;

namespace {

int g_failed = 0;

void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++g_failed;
}

bool is(const std::vector<Loss>& v, size_t i, uint16_t attacker, uint32_t weapon, int damage, bool fatal) {
    return i < v.size() && v[i].attacker == attacker && v[i].weapon == weapon && v[i].damage == damage && v[i].fatal == fatal;
}

constexpr uint32_t kPistol = 0x1B06D571;
const std::pair<uint64_t, uint64_t> kMe{1, 2}, kOther{3, 4};

void own() {
    OwnLosses o;
    check(o.update(kMe, 200, false, 0).empty(), "the first look tells nothing");
    check(o.update(kMe, 200, false, 10).empty(), "nothing lost, nothing told");
    auto v = o.update(kMe, 180, false, 20);
    check(v.size() == 1 && is(v, 0, 0, 0, 20, false), "a fall: 20 lost to nobody");
    check(o.update(kMe, 190, false, 30).empty(), "healing is no damage");

    o.hurt(7, kPistol, 34, 40);
    check(o.update(kMe, 190, false, 41).empty(), "a HURT waits for its loss to show");
    v = o.update(kMe, 156, false, 60);
    check(v.size() == 1 && is(v, 0, 7, kPistol, 34, false), "a HURT is told once, with who and what");
    check(o.update(kMe, 156, false, 80).empty(), "and not again");

    o.hurt(7, kPistol, 10, 100);
    check(o.update(kMe, 156, false, 399).empty(), "the armour may have taken it");
    v = o.update(kMe, 156, false, 400);
    check(v.size() == 1 && is(v, 0, 7, kPistol, 10, false), "a HURT the armour took is told too");

    o.hurt(7, kPistol, 50, 500);
    o.hurt(8, 0, 200, 501);
    v = o.update(kMe, 0, true, 510);
    check(v.size() == 2 && is(v, 0, 7, kPistol, 50, false) && is(v, 1, 8, 0, 200, true), "two at once: the last one killed");
    check(o.update(kMe, 0, true, 520).empty(), "a death is told once");
    o.hurt(7, kPistol, 50, 530);
    check(o.update(kMe, 0, true, 900).empty(), "nothing hurts the dead");
    check(o.update(kMe, 200, false, 910).empty(), "alive again");
    v = o.update(kMe, 0, true, 1000);
    check(v.size() == 1 && is(v, 0, 0, 0, 200, true), "the next death is not the last killer's");

    OwnLosses late;
    late.update(kMe, 50, false, 0);
    late.hurt(9, kPistol, 60, 10);
    v = late.update(kMe, 20, false, 20);
    check(v.size() == 1 && !v[0].fatal, "the loss came before the death");
    v = late.update(kMe, 0, true, 120);
    check(v.size() == 1 && is(v, 0, 9, kPistol, 20, true), "a death right after a HURT is that player's");

    late.hurt(9, kPistol, 60, 130);
    check(late.update(kOther, 10, false, 140).empty() && late.update(kOther, 10, false, 900).empty(), "a new ped of ours starts over");
}

void people() {
    PersonLosses p;
    const PersonLosses::Key a{10, 1}, b{11, 1};
    p.hurt(a, 7, kPistol, 5);
    p.begin();
    check(!p.look(a, 100, false).changed && !p.look(b, 0, true).changed, "first look: also at one already dead");
    p.end();
    p.begin();
    auto s = p.look(a, 70, false);
    check(s.changed && s.damage == 30 && !s.died && !s.byPlayer, "a person lost 30");
    check(!p.ours(a, false, true, 30, false), "our shot passed by, the record does not name us: not ours");
    check(p.ours(a, true, false, 1, false), "the record names us for the first time");
    check(!p.ours(a, true, false, 30, false), "an old record is not a new hit");
    check(p.ours(a, true, true, 30, false), "unless we did something lately");
    check(!p.ours(a, true, true, 1, false), "a wound that bleeds after our hit is not another hit");
    check(p.ours(a, true, true, 1, true), "unless it kills");
    p.end();
    check(p.size() == 1, "one that is gone is forgotten");
    p.hurt(a, 7, kPistol, 70);
    p.begin();
    s = p.look(a, 0, true);
    check(s.died && s.byPlayer && s.hurt.attacker == 7 && s.hurt.weapon == kPistol, "killed by another player's HURT");
    check(!p.look(a, 0, true).changed, "and only once");
}

void seats() {
    Seats s;
    const Seats::Key none{}, car{5, 1}, bike{6, 1};
    check(!s.entered(1, none) && s.entered(1, car) && !s.entered(1, car), "gets in: once");
    check(s.entered(1, bike), "straight into another");
    check(!s.entered(1, none) && s.entered(1, bike), "out, and in again");
    check(!s.entered(2, car), "someone who comes into view driving did not get in now");
    s.forget(1);
    check(!s.entered(1, car), "forgotten: the first look again");
}

void wire() {
    const std::vector<uint8_t> b = {5, 0, 7, 0, 34, 0, 1, 0x71, 0xD5, 0x06, 0x1B, 0, 0, 0, 0};
    Damage d;
    check(readDamage(b, d) && d.victim == 5 && d.attacker == 7 && d.damage == 34 && d.fatal && d.weapon == kPistol, "DAMAGE as the server sends it");
    check(!readDamage({5, 0, 7, 0}, d), "cut short");

    const auto args = damageArgs(12, 0, {0, 0xA2719263u, 9, true}, true);
    check(args.size() == 14 && args[0] == 12 && args[1] == -1 && args[5] == 1 && args[6] == static_cast<int32_t>(0xA2719263u) && args[11] == 1 &&
              args[13] == 9, "FiveM's places");
    check(pack("Ab", {-1, 258}) == std::string("\x92\xda\x00\x02" "Ab\xdc\x00\x02\xd3\xff\xff\xff\xff\xff\xff\xff\xff\xd3\x00\x00\x00\x00\x00\x00\x01\x02", 27),
          "msgpack");
}

}  // namespace

int main() {
    own();
    people();
    seats();
    wire();
    std::printf(g_failed ? "gameevents: %d failed\n" : "gameevents: ok\n", g_failed);
    return g_failed ? 1 : 0;
}
