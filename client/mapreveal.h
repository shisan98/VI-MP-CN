// The whole map in freeroam: the M key opens and closes the game's full map, and the fog over it is lifted everywhere.
//
// Both parts are on game 1.0.2.1 only (PE timestamp 1794606036; any other build: neither, and the log says so).
// Method as shared in the community (2026-12-15); seen in a game on 2026-12-24 (a new game, VODKA): M opens the whole
// map with no fog and no mission icons. docs/ENGINE-ADDRESSES.md lists every address below. Before the first use,
// the build and the first bytes of each function are checked; any mismatch keeps both parts off.
//
// 1. The key: M in freeroam, big_map_key for another one (mapkey.h says who decides). The "map" UI app (joaat
//    "map" = 0x8646B488) is launched directly, without going through the pause menu:
//    the manager is the pointer at +0x999ABD8 (after +0x4EC8B40 makes sure the UI app system is up),
//    +0x4EC8A80 says whether the map is open, +0x2309DB0 fills the 32-byte launch parameters and +0x23098C0 launches
//    (manager, app, sub app, params, close existing, direct).
//    With the map open, the key closes it by giving the game Backspace, its own way back (keyfilter::press, phone.h).
//    In that game three presses that should have closed the map through +0x2308A30 (manager, app, 0, 0) left it up,
//    with no fault in the log, and Backspace closed it: that call is only made where no key can be given.
//    Only while the game is in front and neither the chat, the menu, the F8 console nor a page has the keyboard.
//
// 2. The fog. The game uncovers its map volume by volume: every volume loaded is in one
//    open-addressing table (capacity, a power of two, at +0xAB5D228; the 16-byte entries at +0xAB5D230, the
//    volume's id at +0, 0: empty). After _SET_MINIMAP_FOW_SHOULD_UPDATE(1, map) (0x0815AC2C9CD55EF4) each id is
//    given to 0xD914996C71387FF6(id, map), map 0x36548962. 2 s after the screen is up, and again every 5 minutes for
//    volumes loaded since. The volumes take 2 ms a frame at most, 512 entries at most.
//    The game still stands still for about 0.45 s, once, in the frame after the first pass that uncovers something;
//    the calls themselves take no time. Lifting one volume behind the loading screen did not take it away: it came
//    back with the rest (both seen in the game, 2026-12-24, 3 joins each). "fog lifted" says how long each part took.
//    By itself only in a new game (freeroam ended its prologue): the player's own save (vimp play --save, --story)
//    keeps the map as they uncovered it, since the game may write what we lift into it.
//
// A server's vimp_big_map_key (a key, or none) and vimp_map_reveal (1 or 0) decide for its players. Read once a second,
// so a change reaches the players already in; leaving the server goes back to the above.
//
// Every read and every call is guarded: a fault turns that part off for the session ("map:" lines in the log).
//
// Included inside vimp.cpp's namespace, after freeroam.h and clearworld.h (it uses logf, iniString,
// keyByName, gameInFront, freeroam::g).
#pragma once

#include "mapkey.h"

namespace keyfilter {  // phone.h, below
bool press(int vk, uint64_t ms);
}

namespace mapreveal {

constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1
// Part 1: the "map" UI app
constexpr uint32_t kMapAppHash = 0x8646B488u;
constexpr uint32_t kUiAppMgrPtrRva = 0x999ABD8u;
constexpr uint32_t kUiAppInitRva = 0x4EC8B40u;
constexpr uint32_t kIsMapActiveRva = 0x4EC8A80u;
constexpr uint32_t kParamsInitRva = 0x2309DB0u;
constexpr uint32_t kLaunchUiAppRva = 0x23098C0u;
constexpr uint32_t kCloseUiAppRva = 0x2308A30u;
// Part 2: the fog
constexpr uint32_t kCapAt = 0xAB5D228u;
constexpr uint32_t kTableAt = 0xAB5D230u;
constexpr uint32_t kMap = 0x36548962u;
constexpr uint64_t kRevealVolume = 0xD914996C71387FF6ull;  // (volume id, map)
constexpr uint64_t kShouldUpdate = 0x0815AC2C9CD55EF4ull;  // _SET_MINIMAP_FOW_SHOULD_UPDATE(bool, map)
constexpr uint32_t kPerPass = 512;
constexpr uint64_t kPassMs = 2;  // the volumes' share of a frame

// The first bytes of each function called, as build 1.0.2.1 has them (docs/ENGINE-ADDRESSES.md).
struct Site {
    const char* name;
    uint32_t rva;
    uint8_t n;
    uint8_t bytes[24];
};
constexpr Site kSites[] = {
    {"UI_APP_INIT", kUiAppInitRva, 16, {0xE9, 0x1B, 0x00, 0x00, 0x00, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC, 0xCC}},
    {"IS_MAP_ACTIVE", kIsMapActiveRva, 24, {0x48, 0x83, 0xEC, 0x28, 0xE8, 0xB7, 0x00, 0x00, 0x00, 0xE8, 0xC2, 0x00,
                                            0x00, 0x00, 0x0F, 0xB7, 0x50, 0x28, 0x48, 0x8B, 0x48, 0x20, 0x41, 0xB8}},
    {"UI_APP_PARAMS_INIT", kParamsInitRva, 23, {0x48, 0x89, 0xC8, 0xC5, 0xF8, 0x57, 0xC0, 0x48, 0xC7, 0x41, 0x10, 0x00,
                                                0x00, 0x00, 0x00, 0xC5, 0xF8, 0x11, 0x01, 0x89, 0x51, 0x18, 0xC3}},
    {"LAUNCH_UI_APP", kLaunchUiAppRva, 24, {0x56, 0x57, 0x53, 0x48, 0x83, 0xEC, 0x70, 0x89, 0xD0, 0x8A, 0x94, 0x24,
                                            0xB0, 0x00, 0x00, 0x00, 0x8A, 0x9C, 0x24, 0xB8, 0x00, 0x00, 0x00, 0x4D}},
    {"CLOSE_UI_APP", kCloseUiAppRva, 24, {0x56, 0x57, 0x48, 0x83, 0xEC, 0x38, 0x44, 0x89, 0xC8, 0x4C, 0x8D, 0x4C,
                                          0x24, 0x34, 0x48, 0x89, 0xCF, 0x48, 0x8D, 0x4C, 0x24, 0x20, 0x41, 0x89}},
};
constexpr uint64_t kAgainMs = 5 * 60 * 1000;
constexpr uint64_t kBackMs = 150;  // Backspace held: 150 ms closed the map in the game

struct State {
    bool loaded = false;
    bool checked = false, buildOk = false;  // the game's build, looked at once something is asked for
    int iniKey = 0;           // big_map_key
    int key = 0;              // in force (mapkey::inForce)
    bool reveal = false;      // in force: the server's vimp_map_reveal, else a new game
    uint64_t askedAt = 0;     // when the server's two were last read
    bool keyBroken = false, revealBroken = false;
    bool hotkeyDown = false;
    uint64_t upSince = 0, lastRound = 0, table = 0;
    uint32_t cap = 0, next = 0, ids = 0;
    int rounds = 0, opened = 0, closed = 0;
    // How long this round's parts took, in ms: the first native, the first volume, the slowest volume, the longest
    // time from one of our passes to the next (what the game did with it).
    uint64_t updateMs = 0, firstMs = 0, slowestMs = 0, gapMs = 0, lastPass = 0;
    mapkey::Closing closing;
};
State g;

uint8_t* base() { return static_cast<uint8_t*>(vimp::host::gameBase()); }

bool guardedSame(const uint8_t* at, const uint8_t* want, size_t n) {
    __try {
        return std::memcmp(at, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// The name of the first function whose bytes are not this build's; null if all match.
const char* badSite(const uint8_t* b) {
    for (const Site& s : kSites)
        if (!b || !guardedSame(b + s.rva, s.bytes, s.n)) return s.name;
    return nullptr;
}

// Whether this game is the one the addresses are from. Looked at once, and only when a part is asked for: until then no
// address is touched.
void checkBuild() {
    if (g.checked) return;
    g.checked = true;
    g.buildOk = ::vimp::gamehost::runtime_info().game_build_stamp() == kBuild;
    if (!g.buildOk) {
        logf("map: this game build (%u) is not 1.0.2.1: the M map and the map reveal stay off", ::vimp::gamehost::runtime_info().game_build_stamp());
        return;
    }
    if (const char* bad = badSite(base())) {
        g.buildOk = false;
        logf("map: %s is not what build 1.0.2.1 has there: the M map and the map reveal stay off", bad);
    }
}

// What is in force: the player's key, the server's two, or our own.
void settings(uint64_t now) {
    bool first = !g.loaded;
    if (first) {
        g.loaded = true;
        g.iniKey = keyByName(iniString("big_map_key", "M"));
    } else if (now - g.askedAt < 1000) {
        return;
    }
    g.askedAt = now;
    std::string srv = scripts::serverConvar("vimp_big_map_key");
    int srvReveal = parseConvarBool(scripts::serverConvar("vimp_map_reveal"));
    int key = mapkey::inForce(g.iniKey, !srv.empty(), keyByName(srv), freeroam::g.on);
    bool reveal = srvReveal >= 0 ? srvReveal != 0 : freeroam::g.on && freeroam::g.prologueEnded > 0;
    if (!first && key == g.key && reveal == g.reveal) return;
    g.key = key;
    g.reveal = reveal;
    if (key || reveal) checkBuild();
    logf("map: big map key %s%s, fog reveal %s%s", keyIniName(key).c_str(), srv.empty() ? "" : " (the server has one)",
         reveal ? "on" : "off", srvReveal >= 0 ? " (the server's vimp_map_reveal)" : "");
}

// ---- part 1 ---------------------------------------------------------------------------------------------------
bool guardedIsMapActive(uint8_t* b, bool& out) {
    out = false;
    __try {
        out = reinterpret_cast<bool (*)()>(b + kIsMapActiveRva)();
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedLaunchMap(uint8_t* b, int& resOut, bool& hasMapOut) {
    resOut = -1;
    hasMapOut = false;
    __try {
        reinterpret_cast<void (*)()>(b + kUiAppInitRva)();
        void* mgr = *reinterpret_cast<void**>(b + kUiAppMgrPtrRva);
        if (!mgr || reinterpret_cast<uintptr_t>(mgr) < 0x10000) return false;
        // Is "map" registered? (logged only: the launch is tried either way)
        auto* m = reinterpret_cast<uint8_t*>(mgr);
        uint16_t count = *reinterpret_cast<uint16_t*>(m + 0x28);
        uintptr_t arr = *reinterpret_cast<uintptr_t*>(m + 0x20);
        if (arr >= 0x10000 && count <= 512)
            for (uint16_t i = 0; i < count; ++i)
                if (*reinterpret_cast<uint32_t*>(arr + static_cast<size_t>(i) * 16) == kMapAppHash) {
                    hasMapOut = true;
                    break;
                }
        alignas(16) uint8_t params[32] = {};
        reinterpret_cast<void (*)(void*, uint32_t)>(b + kParamsInitRva)(params, 0u);
        using LaunchFn = int (*)(void*, uint32_t, uint32_t, void*, bool, bool);
        resOut = reinterpret_cast<LaunchFn>(b + kLaunchUiAppRva)(mgr, kMapAppHash, 0u, params, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool guardedCloseMap(uint8_t* b) {
    __try {
        reinterpret_cast<void (*)()>(b + kUiAppInitRva)();
        void* mgr = *reinterpret_cast<void**>(b + kUiAppMgrPtrRva);
        if (!mgr || reinterpret_cast<uintptr_t>(mgr) < 0x10000) return false;
        reinterpret_cast<void (*)(void*, uint32_t, bool, bool)>(b + kCloseUiAppRva)(mgr, kMapAppHash, false, false);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// After a close: says so if the map is still up.
void closeCheck(uint64_t now) {
    if (g.keyBroken || !g.closing.due(now)) return;
    bool active = false;
    if (guardedIsMapActive(base(), active) && active)
        logf("map: still open %llu ms after it was asked to close", (unsigned long long)mapkey::kCheckMs);
}

void hotkeyStep(uint64_t now) {
    closeCheck(now);
    if (!g.key || g.keyBroken) return;
    bool canKey = gameInFront() && !ui::g_typing && !ui::g_menuOpen && !ui::g_consoleOpen && !nui::focused();
    bool down = canKey && (GetAsyncKeyState(g.key) & 0x8000) != 0;
    bool pressed = down && !g.hotkeyDown;
    g.hotkeyDown = down;
    if (!pressed) return;
    uint8_t* b = base();
    bool active = false;
    if (!b || !guardedIsMapActive(b, active)) {
        g.keyBroken = true;
        logf("map: the game's map state could not be read: the map key is off from now on");
        return;
    }
    if (active) {
        bool back = keyfilter::press(VK_BACK, kBackMs);
        if (!back && !guardedCloseMap(b)) {
            g.keyBroken = true;
            logf("map: closing the map faulted: the map key is off from now on");
            return;
        }
        g.closing.ask(now);
        if (++g.closed <= 3 || g.closed % 50 == 0)
            logf("map: asked to close (%s; %d times so far)", back ? "Backspace given to the game" : "the UI app's own close", g.closed);
        return;
    }
    int res = -1;
    bool has = false;
    if (!guardedLaunchMap(b, res, has)) {
        g.keyBroken = true;
        logf("map: opening the map faulted: the map key is off from now on");
        return;
    }
    if (++g.opened <= 3 || g.opened % 50 == 0)
        logf("map: opened (launch said %d; \"map\" %s in the UI apps; %d times so far)", res, has ? "is" : "is not", g.opened);
}

// ---- part 2 ---------------------------------------------------------------------------------------------------
bool readTable(uint32_t& cap, uint64_t& table) {
    uint8_t* b = base();
    if (!b) return false;
    __try {
        cap = *reinterpret_cast<uint32_t*>(b + kCapAt);
        table = *reinterpret_cast<uint64_t*>(b + kTableAt);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return cap && cap <= (1u << 22) && (cap & (cap - 1)) == 0 && table >= 0x10000;
}

bool idAt(uint64_t table, uint32_t i, uint32_t& id) {
    __try {
        id = *reinterpret_cast<uint32_t*>(table + static_cast<uint64_t>(i) * 16);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool shouldUpdate() {
    __try {
        gta::invoke<void>(kShouldUpdate, 1, kMap);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool reveal(uint32_t id) {
    __try {
        gta::invoke<void>(kRevealVolume, id, kMap);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void revealStep(Ped me, uint64_t now) {
    bool up = me.valid() && !DLC::GET_IS_LOADING_SCREEN_ACTIVE() && vimp::gamehost::GameCamera::is_screen_faded_in();
    if (!up) {
        g.upSince = 0;
        return;
    }
    if (!g.upSince) g.upSince = now;
    // Counted from the screen, not from when the reveal came on (a new game: its prologue ended, 3 s after the screen).
    if (now - g.upSince < 2000 || !g.reveal || g.revealBroken) return;
    if (!g.table) {
        if (g.lastRound && now - g.lastRound < kAgainMs) return;
        const uint64_t t0 = nowMs();
        if (!readTable(g.cap, g.table) || !shouldUpdate()) {
            g.revealBroken = true;
            g.table = 0;
            logf("map: the map's volume table could not be read: the map stays as the game left it");
            return;
        }
        g.next = 0;
        g.ids = 0;
        g.lastPass = nowMs();
        g.updateMs = g.lastPass - t0;
        g.firstMs = g.slowestMs = g.gapMs = 0;
        return;  // the volumes from the next frame on
    } else {
        uint32_t cap = 0;
        uint64_t table = 0;
        if (!readTable(cap, table)) {
            g.table = 0;
            g.lastRound = now;
            return;
        }
        if (cap != g.cap || table != g.table) {  // the game grew or moved the table: from the start
            g.cap = cap;
            g.table = table;
            g.next = 0;
            g.ids = 0;
        }
    }
    const uint64_t start = nowMs();
    if (start - g.lastPass > g.gapMs) g.gapMs = start - g.lastPass;
    uint32_t end = g.next + kPerPass < g.cap ? g.next + kPerPass : g.cap;
    for (; g.next < end; ++g.next) {
        const uint64_t t0 = nowMs();
        if (t0 - start >= kPassMs) break;
        uint32_t id = 0;
        if (!idAt(g.table, g.next, id) || (id && !reveal(id))) {
            g.revealBroken = true;
            g.table = 0;
            logf("map: revealing faulted at entry %u: the rest of the map stays covered", g.next);
            return;
        }
        if (!id) continue;
        const uint64_t took = nowMs() - t0;
        if (!g.ids++) g.firstMs = took;
        if (took > g.slowestMs) g.slowestMs = took;
    }
    g.lastPass = nowMs();
    if (g.next >= g.cap) {
        if (++g.rounds <= 2 || g.rounds % 12 == 0)
            logf("map: fog lifted from %u volumes (table of %u; round %d, again in %llu min; update asked in %llu ms, "
                 "first volume %llu ms, slowest %llu ms, longest wait between passes %llu ms)",
                 g.ids, g.cap, g.rounds, (unsigned long long)(kAgainMs / 60000), (unsigned long long)g.updateMs,
                 (unsigned long long)g.firstMs, (unsigned long long)g.slowestMs, (unsigned long long)g.gapMs);
        g.table = 0;
        g.lastRound = now;
    }
}

void step(Ped me, uint64_t now) {
    settings(now);
    if (!g.buildOk) return;
    hotkeyStep(now);
    revealStep(me, now);
}

}  // namespace mapreveal
