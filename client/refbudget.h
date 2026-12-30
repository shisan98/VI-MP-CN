// How many script references VI:MP may still make for the game's own entities (clearworld.h guardedMakeRef).
//
// Natives take a reference, not an entity pointer, and the game keeps references in a table of fixed size. An entity
// keeps its place until it is deleted, and with no place left the game stops itself (int3 at game+0xD3BBEF), on
// whichever thread asks next. So a part of the table is always left to the game.
#pragma once
#include <cstdint>

namespace refbudget {

// List: the objects GetGamePool lists for resources, many of them and far away. They leave half of the table, so that
// the client's own work (people, traffic, the world sweep) still gets its references in a crowded place.
// Objects: the ones the client looks at itself, near us (broken, moved, doors). A street has hundreds, and each keeps its
// place for as long as the game has it: they stop short of what is left for the people and the traffic.
enum class For { Client, List, Objects };

inline uint32_t kept(uint32_t capacity, For who = For::Client) {
    if (who == For::List) return capacity / 2;
    if (who == For::Objects) return capacity / 8 * 3;
    return capacity / 4;
}

// 0: none. Also for numbers that are no table's.
inline uint32_t room(uint32_t capacity, uint32_t used, For who = For::Client) {
    if (!capacity || used > capacity) return 0;
    const uint32_t left = capacity - used, keep = kept(capacity, who);
    return left > keep ? left - keep : 0;
}

}  // namespace refbudget
