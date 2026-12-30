// unseen.h without the game. Exit 0: all passed.
#include "unseen.h"

#include <cstdio>

int main() {
    using namespace unseen;
    int n = 0, bad = 0;
    auto check = [&](bool ok, const char* what) {
        ++n;
        if (!ok) ++bad, std::printf("FAILED: %s\n", what);
    };
    Look l;
    // The bytes proto's unseen_bytes checks too.
    check(write(Look{true, 128}) == std::vector<uint8_t>{1, 128}, "bytes");
    check(read({1, 128, 9}, l) && l.hidden && l.alpha == 128, "read, with more after it");
    check(read({0, 255}, l) && l == Look{}, "whole");
    check(!read({1}, l) && !read({}, l), "too short");

    Asked a;
    check(!a.any() && a.told(7, false, 0) == Look{}, "hidden by the game, not by a script: not told");
    a.of(7).hidden = true;
    check(a.any() && a.told(7, false, 255).hidden, "hidden by a script");
    check(!a.told(7, true, 255).hidden, "the game shows it: not told");
    a.of(7).alpha = 100;
    check(a.told(7, false, 100) == Look{true, 100}, "both");
    check(a.told(7, false, 255) == Look{true, 255}, "the game has it whole again");
    check(a.told(8, false, 100) == Look{} && !a.any(), "another body starts over");

    Cars c;
    Look said;
    c.ask({5, 1}, said, 1, -1);
    check(c.asked.empty(), "a car: shown while in view, nothing to keep");
    c.ask({5, 1}, said, 0, -1);
    check(!c.tell({6, 1}, false, 255, said) && c.tell({5, 1}, false, 255, said) && said == Look{true, 255}, "a car: hidden, told");
    check(!c.tell({5, 1}, false, 255, said), "a car: told once");
    c.ask({5, 1}, said, -1, 300);
    c.ask({5, 1}, said, 1, -1);
    check(c.tell({5, 1}, true, 255, said) && said == Look{} && c.asked.empty(), "a car: shown again, told, forgotten");
    said = Look{true, 90};  // its last owner hid it
    c.ask({7, 1}, said, 1, -1);
    check(c.tell({7, 1}, true, 90, said) && said == Look{false, 90}, "a car handed to us: only what our script changed");
    std::printf("unseen_test: %d checks, %d failed\n", n, bad);
    return bad ? 1 : 0;
}
