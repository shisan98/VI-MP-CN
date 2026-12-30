// The game's list of doors, looked in before a native that would add to it (VI:MP).
//
// The game keeps a record of each door in a list of fixed size (1250 in 1.0.2.1), full by the time the world is up; a
// new one takes the place of one that nothing uses. GET_DOOR_FROM_ENTITY does not only look: it adds a record for
// whatever object of the map it is asked about, door or not, and marks the record as a script's, which never makes
// room again. The natives that take a door's id do so too. Once no record can go the game stops in the middle (a
// fault) with the list still locked, and freezes for good at the next door it needs: seen after a few places of the
// map, 2026-12-26. A door that stands in the world has its record already: the game makes it with the door's body.
//
// So the question about an object is answered from here, with nothing added or marked: the id of its record, or 0. An
// id with no record is refused when the list is full. No Windows and no game in here: tests/doorlisttest.cpp runs it
// on any system.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace door_list {

enum class Takes { Nothing, Object, Id, Name };  // what a native adds to the list by: its first argument

// Every native of 1.0.2.1 from which the game's "find or add" (0x135EE10) is reached.
inline Takes takes(uint64_t native) {
    switch (native) {
        case 0x00D31BCE46639701ull:  // GET_DOOR_FROM_ENTITY
            return Takes::Object;
        case 0x99F2649F4A35382Eull: case 0xB8F41C8FCC445A9Full:
            return Takes::Name;
        case 0xA1F27C0D57E673AAull:  // CLOSE_DOOR
        case 0xD86113579EC79365ull:  // SET_DOOR_OPEN_RATIO
        case 0x395269F19E3F424Eull:  // the door flags a script asks for
        case 0xADC134C21B0AB75Dull:  // and takes back
        case 0x0D3F1ADC72DBF7CBull: case 0x14F139BAADCF40CBull: case 0x313A665390F9BECDull: case 0x399E0B206844DDFFull:
        case 0x3A20BEF482A4EB87ull: case 0x5FADB2F0AE3EEE7Dull: case 0x63A4C87D28A78ABDull: case 0x74747C1F19CCFE39ull:
        case 0x8D486C72956C89A0ull: case 0xB7D41A12927A624Full: case 0xC42EE9A73E81C1ECull: case 0xC4502554656C40E2ull:
        case 0xCC07BD2C9EB2F4BAull: case 0xCFF9370180BA74ABull: case 0xE7B4FE10ADC1E3B8ull: case 0xF0959BCF3DE80019ull:
            return Takes::Id;
        default:
            return Takes::Nothing;
    }
}

// Game build 1.0.2.1. Used only when all the bytes match.
constexpr uint32_t kFindRva = 0x686700, kObjectRva = 0x133BBD0, kKeyRva = 0x52CAC70, kIdRva = 0x5335670, kNameRva = 0x135F2E0,
                   kPoolRva = 0x135EF45;  // `mov rcx, [the list's records]`, in "add"
constexpr uint8_t kFindBytes[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x54, 0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x28, 0x8B, 0x05};
constexpr uint8_t kObjectBytes[] = {0x56, 0x48, 0x83, 0xEC, 0x20, 0xE8, 0xF6, 0xB6, 0x0F, 0xFF, 0x48, 0x85, 0xC0, 0x74, 0x1E};
constexpr uint8_t kKeyBytes[] = {0x56, 0x57, 0x48, 0x83, 0xEC, 0x28, 0xC5, 0xF8, 0x57, 0xC0, 0xC5, 0xF8, 0x11, 0x02, 0x8B, 0x81};
constexpr uint8_t kIdBytes[] = {0x48, 0x83, 0xEC, 0x38, 0xC5, 0xF8, 0x28, 0x01, 0x48, 0x89, 0xD0, 0x48, 0x8D, 0x54, 0x24, 0x20};
constexpr uint8_t kNameBytes[] = {0x44, 0x8B, 0x0D, 0xB1, 0x35, 0x8C, 0x06, 0x45, 0x85, 0xC9, 0x74, 0x2E, 0x41, 0x89, 0xD0};
constexpr uint8_t kPoolBytes[] = {0x48, 0x8B, 0x0D, 0xA4, 0x3E, 0x8C, 0x06, 0x8B, 0x51, 0x0C, 0x3B, 0x51, 0x10, 0x0F, 0x85};

struct List {
    void* (*object)(const uint64_t* ref) = nullptr;             // of an entity as scripts have it; null: gone
    void* (*key)(void* object, uint64_t* key) = nullptr;        // 16 bytes, all 0 when the map has none for it
    uint64_t* (*id)(const uint64_t* key, uint64_t* id) = nullptr;
    uint64_t* (*named)(uint64_t* id, uint32_t name) = nullptr;  // 0: no door has that name
    void* (*find)(uint64_t id) = nullptr;                       // its record, or null; adds nothing
    const uint8_t* const* pool = nullptr;                       // the records: how many fit at +0x0C, are in use at +0x10
    bool known() const { return find != nullptr; }
};

inline List bind(uint8_t* base, uint32_t imageSize) {
    List l;
    const auto is = [&](uint32_t rva, const uint8_t* bytes, size_t n) {
        return rva + n + 8 <= imageSize && std::memcmp(base + rva, bytes, n) == 0;
    };
    if (!is(kFindRva, kFindBytes, sizeof kFindBytes) || !is(kObjectRva, kObjectBytes, sizeof kObjectBytes) ||
        !is(kKeyRva, kKeyBytes, sizeof kKeyBytes) || !is(kIdRva, kIdBytes, sizeof kIdBytes) ||
        !is(kNameRva, kNameBytes, sizeof kNameBytes) || !is(kPoolRva, kPoolBytes, sizeof kPoolBytes))
        return l;
    int32_t d;
    std::memcpy(&d, base + kPoolRva + 3, 4);
    l.pool = reinterpret_cast<const uint8_t* const*>(base + kPoolRva + 7 + d);
    l.object = reinterpret_cast<decltype(l.object)>(base + kObjectRva);
    l.key = reinterpret_cast<decltype(l.key)>(base + kKeyRva);
    l.id = reinterpret_cast<decltype(l.id)>(base + kIdRva);
    l.named = reinterpret_cast<decltype(l.named)>(base + kNameRva);
    l.find = reinterpret_cast<decltype(l.find)>(base + kFindRva);
    return l;
}

inline bool full(const List& l) {
    const uint8_t* p = *l.pool;
    if (!p) return true;  // the game has not made it yet
    uint32_t fit, used;
    std::memcpy(&fit, p + 0x0C, 4);
    std::memcpy(&used, p + 0x10, 4);
    return used >= fit;
}

// Whether the native is not to be called, and what it answers then (0: nothing). Not known (another build of the
// game): only the question about an object is kept from it, as it is asked of every object near us.
inline bool instead(const List& l, uint64_t native, const uint64_t* args, int argc, uint64_t& answer) {
    answer = 0;
    const Takes by = takes(native);
    if (by == Takes::Nothing || argc < (by == Takes::Object ? 2 : 1)) return false;
    if (!l.known()) return by == Takes::Object;
    alignas(16) uint64_t ref[2] = {args[0], by == Takes::Object ? args[1] : 0};
    uint64_t id = 0;
    if (by == Takes::Object) {
        alignas(16) uint64_t key[2] = {};
        void* object = ref[0] ? l.object(ref) : nullptr;
        if (!object) return true;
        l.key(object, key);
        if (key[0] || key[1]) l.id(key, &id);
        if (id && l.find(id)) answer = id;
        return true;
    }
    if (by == Takes::Name) l.named(&id, static_cast<uint32_t>(args[0]));
    else id = args[0];
    return id && full(l) && !l.find(id);
}

}  // namespace door_list
