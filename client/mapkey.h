// Which key opens the game's full map, and what a press of it does (mapreveal.h). No game and no Windows here:
// mapkey_test.cpp.
#pragma once

#include <cstdint>

namespace mapkey {

constexpr int kDefault = 'M';

// The key in force (0: none). `mine`: big_map_key as keyByName reads it. A key of the player's own wins, then the
// server's vimp_big_map_key (`serverSet`: it has one; `server` 0: "none", for a server that uses M for something else),
// then M. M and "none" in vimp.ini are not a choice of the player's: every vimp.ini written before this had
// "none", and the launcher writes the default down when it saves. `on`: this game has the map key by default (freeroam).
constexpr int inForce(int mine, bool serverSet, int server, bool on) {
    if (mine && mine != kDefault) return mine;
    if (serverSet) return server;
    return on ? kDefault : 0;
}

// Closing the map: the game is given its own "back" key, and looked at again kCheckMs later.
constexpr uint64_t kCheckMs = 1000;

struct Closing {
    uint64_t askedAt = 0;  // 0: nothing asked

    void ask(uint64_t now) { askedAt = now ? now : 1; }
    // Once per ask, kCheckMs after it: true when it is time to see whether the map went.
    bool due(uint64_t now) {
        if (!askedAt || now - askedAt < kCheckMs) return false;
        askedAt = 0;
        return true;
    }
};

}  // namespace mapkey
