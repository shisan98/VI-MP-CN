// door_list.h without the game: g++ -std=c++17 -o doorlisttest client/host/tests/doorlisttest.cpp
#include <cstdio>
#include <set>
#include <vector>
#include "../door_list.h"

using namespace door_list;

namespace {
int g_errors = 0;
void check(bool ok, const char* what) {
    if (!ok) std::printf("FAILED: %s\n", what), ++g_errors;
}

constexpr uint64_t kAsk = 0x00D31BCE46639701ull, kClose = 0xA1F27C0D57E673AAull, kByName = 0xB8F41C8FCC445A9Full;
std::set<uint64_t> g_records;  // ids
int g_finds = 0;
uint8_t g_pool[0x20];
const uint8_t* g_poolAt = g_pool;
void room(uint32_t fit, uint32_t used) { std::memcpy(g_pool + 0x0C, &fit, 4), std::memcpy(g_pool + 0x10, &used, 4); }

// An object here is its ref's first word: 1 is gone, 2 has no key, any other has itself for key and id.
void* object(const uint64_t* ref) { return ref[0] == 1 ? nullptr : reinterpret_cast<void*>(ref[0]); }
void* key(void* o, uint64_t* k) { k[0] = o == reinterpret_cast<void*>(2) ? 0 : reinterpret_cast<uint64_t>(o), k[1] = 0; return k; }
uint64_t* idOf(const uint64_t* k, uint64_t* id) { *id = k[0]; return id; }
uint64_t* named(uint64_t* id, uint32_t name) { *id = name == 5 ? 500 : 0; return id; }
void* find(uint64_t id) { ++g_finds; return g_records.count(id) ? g_pool : nullptr; }

uint64_t g_answer = 0;
bool ref(const List& l, uint64_t native, uint64_t a, uint64_t b = 9) {
    const uint64_t args[2] = {a, b};
    return instead(l, native, args, 2, g_answer);
}
bool says(const List& l, uint64_t a, uint64_t id) { return ref(l, kAsk, a) && g_answer == id; }
}  // namespace

int main() {
    const List l{object, key, idOf, named, find, &g_poolAt};
    g_records = {100, 500};
    for (uint32_t used : {0u, 1250u}) {
        room(1250, used);
        check(says(l, 100, 100), "a door the game has: its id, and the game is not asked, as that marks it");
        check(says(l, 200, 0), "an object with no record: no door, room or not");
        check(says(l, 1, 0), "an object that is gone");
        check(says(l, 2, 0), "an object the map has no key for");
        check(says(l, 0, 0), "no object");
        check(!ref(l, kClose, 100), "a door the game has: moved");
        check(!ref(l, kByName, 5) && !ref(l, kByName, 6), "by name: one it has, and a name no door has");
        check(!ref(l, 0x12345, 200), "another native: not looked at");
    }
    room(1250, 1249);
    check(!ref(l, kClose, 200), "a door of far away, with room for it: a script may lock it");
    room(1250, 1250);
    check(ref(l, kClose, 200), "with no room: refused");
    g_records.erase(500);
    check(ref(l, kByName, 5), "a name whose door has no record, with no room: refused");
    g_poolAt = nullptr;
    check(ref(l, kClose, 200), "before the game has made the list: refused");
    g_poolAt = g_pool;

    const uint64_t one[1] = {200};
    check(!instead(l, kAsk, one, 1, g_answer), "too few arguments: the game's own answer");
    g_finds = 0;
    const List other;
    check(says(other, 100, 0) && !ref(other, kClose, 200) && !g_finds, "another build of the game: objects are not asked about");

    std::vector<uint8_t> image(0x5400000);
    check(!bind(image.data(), static_cast<uint32_t>(image.size())).known(), "other bytes: not bound");
    const auto put = [&](uint32_t rva, const uint8_t* b, size_t n) { std::memcpy(image.data() + rva, b, n); };
    put(kFindRva, kFindBytes, sizeof kFindBytes), put(kObjectRva, kObjectBytes, sizeof kObjectBytes);
    put(kKeyRva, kKeyBytes, sizeof kKeyBytes), put(kIdRva, kIdBytes, sizeof kIdBytes);
    put(kNameRva, kNameBytes, sizeof kNameBytes), put(kPoolRva, kPoolBytes, sizeof kPoolBytes);
    const List b = bind(image.data(), static_cast<uint32_t>(image.size()));
    check(b.known() && reinterpret_cast<const uint8_t*>(b.pool) == image.data() + 0x7C22DF0, "the game's bytes: bound, the list at 0x7C22DF0");
    check(!bind(image.data(), 0x1000000).known(), "an image too small for them: not bound");
    std::printf(g_errors ? "%d errors\n" : "ok\n", g_errors);
    return g_errors != 0;
}
