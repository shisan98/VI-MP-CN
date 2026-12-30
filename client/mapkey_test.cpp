#include <cstdio>

#include "mapkey.h"

static int g_fail = 0;

static void check(bool ok, const char* what) {
    if (!ok) {
        std::printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

int main() {
    using mapkey::inForce;
    check(inForce(0, false, 0, true) == 'M', "an old vimp.ini's none, no server key: M");
    check(inForce('M', false, 0, true) == 'M', "the default written down: M");
    check(inForce('J', false, 0, true) == 'J', "the player's own key");
    check(inForce('J', true, 'K', true) == 'J', "the player's own key wins over the server's");
    check(inForce('J', true, 0, true) == 'J', "and over a server that has none");
    check(inForce(0, true, 'K', true) == 'K', "the server's key");
    check(inForce('M', true, 'K', true) == 'K', "the default written down does not hide the server's key");
    check(inForce('M', true, 0, true) == 0, "a server with none: M is free");
    check(inForce('M', false, 0, false) == 0, "a story game: no key by itself");
    check(inForce(0, true, 'K', false) == 'K', "a story game on a server with a key");

    mapkey::Closing c;
    check(!c.due(5000), "nothing asked: nothing to look at");
    c.ask(5000);
    check(!c.due(5000 + mapkey::kCheckMs - 1), "too soon");
    check(c.due(5000 + mapkey::kCheckMs), "time to look");
    check(!c.due(9000), "once");
    c.ask(0);
    check(c.due(mapkey::kCheckMs + 1), "asked at 0 counts");

    if (!g_fail) std::printf("mapkey: ok\n");
    return g_fail ? 1 : 0;
}
