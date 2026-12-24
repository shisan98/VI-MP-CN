// Going in and out of an interior (F16), with no game: indoors_test.exe checks it. The game side is indoorsync.h.
//
// A ped belongs to a room of an interior or to the outside; the game draws and lights it by that. Our own ped changes as
// it walks through a door. A copy that is placed or walked by its player's poses may miss the door: it then stands in a
// room while it counts as outside (or the other way round) and is not drawn, or badly lit.
// The room's key is a hash of the map's data, the same in every game (an interior's own handle is not: never sent).
// NODE_INDOORS (29: u32 the room's key, 0 outside; the server passes it on as any node, an older client ignores it):
// once the room has been the same for kSettleMs.
// A copy whose room is not its player's for kWrongMs is put right: into the interior it stands in (the game finds the
// room by its place), or out. At most kTries times for one room, kTryMs apart: a room this game does not have is let be.
#pragma once
#include <cstdint>
#include <vector>

namespace indoors {

constexpr uint8_t NODE_INDOORS = 29;
constexpr uint64_t kSettleMs = 300;
constexpr uint64_t kWrongMs = 1000;
constexpr uint64_t kTryMs = 2000;
constexpr int kTries = 3;

inline std::vector<uint8_t> write(uint32_t room) {
    return {static_cast<uint8_t>(room), static_cast<uint8_t>(room >> 8), static_cast<uint8_t>(room >> 16), static_cast<uint8_t>(room >> 24)};
}
inline bool read(const std::vector<uint8_t>& d, uint32_t& room) {
    if (d.size() < 4) return false;
    room = d[0] | d[1] << 8 | d[2] << 16 | static_cast<uint32_t>(d[3]) << 24;
    return true;
}

// Ours: when to say our room.
struct Sender {
    bool said = false;
    uint32_t sent = 0;
    uint32_t seen = 0;
    uint64_t since = 0;  // `seen` since then
    bool step(uint32_t room, uint64_t now) {
        if (!since || room != seen) {
            seen = room;
            since = now ? now : 1;
        }
        if ((said && room == sent) || now - since < kSettleMs) return false;
        said = true;
        sent = room;
        return true;
    }
};

enum class Do { None, PutIn, PutOut };

// One copy.
struct Copy {
    uint32_t want = 0;
    uint64_t wrongAt = 0, triedAt = 0;
    int tries = 0;
    void told(uint32_t room) {
        if (room == want) return;
        want = room;
        wrongAt = 0;
        triedAt = 0;
        tries = 0;
    }
    // `have`: the copy's room. `interior`: there is one, loaded, where it stands.
    Do step(uint32_t have, bool interior, uint64_t now) {
        // In another room of an interior its player is in too: the game moves it as it walks; only in or out matters.
        const bool right = want == have || (want && have);
        if (right) {
            wrongAt = 0;
            if (want == have) tries = 0;
            return Do::None;
        }
        if (!wrongAt) wrongAt = now ? now : 1;
        if (now - wrongAt < kWrongMs || tries >= kTries || (triedAt && now - triedAt < kTryMs)) return Do::None;
        // Not there yet: the interior has not loaded, or the copy still walks to the door.
        if (want ? !interior : interior) return Do::None;
        ++tries;
        triedAt = now ? now : 1;
        return want ? Do::PutIn : Do::PutOut;
    }
};

}  // namespace indoors
