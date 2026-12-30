// A player or a vehicle a script hides or makes see-through (L15: an admin's noclip, a shop's fitting room), with no game:
// unseen_test.exe checks it. The game side is unseensync.h.
//
// NODE_UNSEEN (34, on a player, about itself, or on a vehicle, from its owner: u8 flags, bit 0 hidden; u8 how opaque, 255 whole). The server passes it on as
// any node, and leaves a hidden player out of the far map blips; an older client ignores it.
// Only what a script asked for counts, and only while the game agrees: the game and VI:MP hide our ped for a moment on their
// own (a change of body, a loading screen), and nobody may vanish from the other games for that.
#pragma once
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace unseen {

constexpr uint8_t NODE_UNSEEN = 34;

struct Look {
    bool hidden = false;
    uint8_t alpha = 255;
    bool operator==(const Look& o) const { return hidden == o.hidden && alpha == o.alpha; }
    bool operator!=(const Look& o) const { return !(*this == o); }
};

inline std::vector<uint8_t> write(const Look& l) { return {static_cast<uint8_t>(l.hidden ? 1 : 0), l.alpha}; }
// false: not one. Bytes after the second, from a newer sender, are ignored.
inline bool read(const std::vector<uint8_t>& d, Look& l) {
    if (d.size() < 2) return false;
    l.hidden = (d[0] & 1) != 0;
    l.alpha = d[1];
    return true;
}

// What is told of `want`: `visible` and `alpha` are the game's.
inline Look agreed(const Look& want, bool visible, int alpha) {
    Look l;
    l.hidden = want.hidden && !visible;
    if (want.alpha != 255 && alpha >= 0 && alpha < 255) l.alpha = static_cast<uint8_t>(alpha);
    return l;
}
// A script's call on `w`. visible: 0 or 1, -1 not said; alpha: 0 to 255, -1 not said.
inline void put(Look& w, int visible, int alpha) {
    if (visible >= 0) w.hidden = visible == 0;
    if (alpha >= 0) w.alpha = static_cast<uint8_t>(alpha > 255 ? 255 : alpha);
}

// What scripts asked of vehicles, by the entity: a car may be hidden before the server has a number for it.
using Key = std::pair<uint64_t, uint64_t>;  // the game's reference to it, both halves
struct Cars {
    std::map<Key, Look> asked;
    // `now`: how everyone has it. Showing one that is in view keeps nothing: scripts do that to every car they make.
    void ask(const Key& car, const Look& now, int visible, int alpha) {
        auto it = asked.find(car);
        Look w = it != asked.end() ? it->second : now;
        put(w, visible, alpha);
        if (it != asked.end()) it->second = w;
        else if (w != now) asked[car] = w;
    }
    // True: `said`, how everyone has it, is now something else, to tell.
    bool tell(const Key& car, bool visible, int alpha, Look& said) {
        auto it = asked.find(car);
        if (it == asked.end()) return false;
        const Look l = agreed(it->second, visible, alpha);
        if (it->second == Look{}) asked.erase(it);
        if (l == said) return false;
        said = l;
        return true;
    }
};

// What scripts asked of our ped. `ped` tells one body from the next: a new one starts as the game made it.
struct Asked {
    uint64_t ped = 0;
    Look want;
    Look& of(uint64_t p) {
        if (p != ped) *this = Asked{p, {}};
        return want;
    }
    bool any() const { return want != Look{}; }
    Look told(uint64_t p, bool visible, int alpha) { return agreed(of(p), visible, alpha); }
};

}  // namespace unseen
