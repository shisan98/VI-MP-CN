// pausemenu.cpp: the two hooks (pausemenu.h). They do what modsdk's game/gta6/mods_menu_hooks.cpp does (MIT, Copyright
// (c) 2026 The modsdk authors, commit f969a7de; third_party/modsdk/LICENSE), written again for VI:MP: our pages
// instead of its mods, the first bytes checked before hooking, and modsdk's own loader left alone.
#include "pausemenu.h"
#include "map_layout.h"

#include <windows.h>

#include <atomic>
#include <cstdarg>
#include <cstdio>
#include <cwchar>
#include <initializer_list>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>

#include "MinHook.h"

namespace pausemenu {

namespace {

constexpr uint32_t kBuild = 1794606036u;  // game_scarlett_master.exe 1.0.2.1

// docs/ENGINE-ADDRESSES.md, "Pause menu".
constexpr uintptr_t kReadDocument = 0x9DF920;  // void (ctx, out, const u8* data, i32 size, const char* ext, x)
constexpr uintptr_t kUiEvent = 0x1B96760;      // u8 (manager, u32 channel, const u32* payload)
constexpr uint8_t kReadDocumentBytes[] = {0x41, 0x56, 0x56, 0x57, 0x53, 0x48, 0x81, 0xEC, 0x38, 0x01, 0x00, 0x00,
                                          0x41, 0x81, 0x38, 0x50, 0x53, 0x49, 0x4E};
constexpr uint8_t kUiEventBytes[] = {0x41, 0x57, 0x41, 0x56, 0x41, 0x55, 0x41, 0x54, 0x56, 0x57, 0x55, 0x53,
                                     0x48, 0x81, 0xEC, 0x78, 0x01, 0x00, 0x00};

using ReadDocumentFn = void(__fastcall*)(void* context, void* out, const uint8_t* data, int size, const char* ext,
                                         void* x);
using UiEventFn = uint8_t(__fastcall*)(void* manager, uint32_t channel, const uint32_t* payload);

ReadDocumentFn g_readDocument = nullptr;
UiEventFn g_uiEvent = nullptr;
LogFn g_log = nullptr;
Hooks g_hooks;
std::atomic<bool> g_on{false};
bool g_hooked = false;  // this copy made the two hooks
uint8_t* g_base = nullptr;

// ---- the hub: one per game, whatever copy of vimp.asi hooked -------------------------------------------------------
// A loader may load vimp.asi again, and the copy it unloads may stay in memory (seen 2026-12-18 with ViceHook: two
// vimp.asi in the game, the first never let go). Its hooks then stay too. So the hooks only call through a small
// table the whole game shares, found by a named mapping of this process, and the newest copy puts its own two
// functions there: the menu is always the live copy's. Only raw bytes cross it (each copy has its own heap).
using BuildFn = bool (*)(const uint8_t* data, int size, const uint8_t** out, int* outSize);
using DecodeFn = bool (*)(uint32_t channel, const uint32_t* payload);

constexpr uint32_t kHubMagic = 0x4D504D56u;  // "VMPM"
constexpr uint32_t kHubVersion = 1;

struct Hub {
    uint32_t magic, version;
    BuildFn volatile build;    // the live copy's, or null: the game's own menu
    DecodeFn volatile decode;
    HMODULE owner;              // the copy whose functions those are
};

Hub* g_hub = nullptr;
HANDLE g_hubMap = nullptr;

// The game's hub: found (made = false) or made now. Null when it cannot be had.
Hub* findHub(bool& made) {
    made = false;
    wchar_t name[64];
    swprintf(name, 64, L"Local\\vimp-pausemenu-%lu", GetCurrentProcessId());
    HANDLE m = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, sizeof(void*), name);
    if (!m) return nullptr;
    const bool existed = GetLastError() == ERROR_ALREADY_EXISTS;
    auto** slot = static_cast<Hub**>(MapViewOfFile(m, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(void*)));
    if (!slot) {
        CloseHandle(m);
        return nullptr;
    }
    g_hubMap = m;  // kept open: the name lives while one copy holds it
    if (existed && *slot) return *slot;
    // Never freed: a copy that stays in memory may still read it.
    auto* hub = static_cast<Hub*>(VirtualAlloc(nullptr, sizeof(Hub), MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
    if (!hub) return nullptr;
    hub->magic = kHubMagic;
    hub->version = kHubVersion;
    *slot = hub;
    made = true;
    return hub;
}

HMODULE selfModule() {
    HMODULE m = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&selfModule), &m);
    return m;
}

std::mutex g_lock;
std::vector<pm::Page> g_pages;  // the ones the game shows (the last built)
std::vector<uint8_t> g_built[2];  // the game reads the last one while we may build the next
int g_which = 0;
std::atomic<int> g_builds{0}, g_events{0};
std::atomic<bool> g_modsdkSaid{false};

void say(const char* fmt, ...) {
    if (!g_log) return;
    char line[512];
    va_list a;
    va_start(a, fmt);
    vsnprintf(line, sizeof line, fmt, a);
    va_end(a);
    g_log(line);
}

bool contains(const uint8_t* data, size_t size, std::string_view text) {
    return std::string_view(reinterpret_cast<const char*>(data), size).find(text) != std::string_view::npos;
}

// The pause menu's layout, by what only it holds (pm::build checks the rest).
bool isPauseMenu(const uint8_t* data, int size) {
    if (data == nullptr || size < 8 || size > (4 << 20) || std::memcmp(data, "RBF0", 4) != 0) return false;
    auto n = static_cast<size_t>(size);
    return contains(data, n, "SCRN_PauseMenu") && contains(data, n, "PREFAB_List_Item_Settings") &&
           contains(data, n, "SS_SaveGame_Index_Open");
}

// modsdk's loader came in after us: it hooks these same functions, so we stand aside (its Mods entry stays).
bool modsdkHere() {
    if (!GetModuleHandleW(L"modsdk.dll")) return false;
    if (!g_modsdkSaid.exchange(true)) say("pause menu: modsdk.dll is in the game: no VI:MP entry, its Mods entry stays");
    return true;
}

// Builds the layout with our entry; false leaves the game's own. Never throws.
bool buildMenu(const uint8_t* data, int size, const uint8_t*& outData, int& outSize) {
    try {
        std::vector<pm::Page> pages = g_hooks.pages ? g_hooks.pages() : std::vector<pm::Page>{};
        std::lock_guard<std::mutex> hold(g_lock);
        int next = g_which ^ 1;
        std::string error;
        if (!pm::build(data, static_cast<size_t>(size), pages, g_built[next], &error)) {
            say("pause menu: no VI:MP entry this time: %s", error.c_str());
            return false;
        }
        g_which = next;
        g_pages = std::move(pages);
        outData = g_built[next].data();
        outSize = static_cast<int>(g_built[next].size());
        int n = ++g_builds;
        if (n <= 3 || n % 50 == 0)
            say("pause menu: VI:MP entry built (%zu pages, %d bytes for the game's %d; %d so far)", g_pages.size(),
                outSize, size, n);
        return true;
    } catch (...) {
        say("pause menu: building the VI:MP entry failed: the game's own menu this time");
        return false;
    }
}

// The map's own screen (map_layout.h), read on the same way.
bool buildMap(const uint8_t* data, int size, const uint8_t*& outData, int& outSize) {
    static std::vector<uint8_t> built[4];  // the game reads two of them in a row; each stays until it is needed again
    static size_t next = 0;
    static int maps = 0;
    try {
        std::lock_guard<std::mutex> hold(g_lock);
        auto& out = built[next];
        std::string error;
        if (!map_layout::build(data, static_cast<size_t>(size), map_layout::hidden(), out, &error)) {
            say("map screen: the game's own this time: %s", error.c_str());
            return false;
        }
        next = (next + 1) % 4;
        outData = out.data();
        outSize = static_cast<int>(out.size());
        if (++maps <= 4) say("map screen: built (%d bytes for the game's %d)", outSize, size);
        return true;
    } catch (...) {
        say("map screen: building it failed: the game's own this time");
        return false;
    }
}

// This copy's side of the hub.
bool ourBuild(const uint8_t* data, int size, const uint8_t** out, int* outSize) {
    if (map_layout::which(data, static_cast<size_t>(size)) != map_layout::Screen::None) return buildMap(data, size, *out, *outSize);
    if (modsdkHere()) return false;
    return buildMenu(data, size, *out, *outSize);
}

bool ourDecode(uint32_t channel, const uint32_t* payload) {
    pm::Event event;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        event = pm::decode(channel, payload, g_pages);
    }
    if (event.kind == pm::Event::Kind::None) return false;
    int n = ++g_events;
    if (n <= 5 || n % 50 == 0)
        say("pause menu: %s on page %zu, entry %zu (%d so far)", event.kind == pm::Event::Kind::Select ? "select" : "step",
            event.page, event.entry, n);
    try {
        if (g_hooks.event) g_hooks.event(event);
    } catch (...) {
    }
    return true;
}

// The hooks: in whichever copy made them, calling the live copy through the hub.
void __fastcall readDocument(void* context, void* out, const uint8_t* data, int size, const char* ext, void* x) {
    if (isPauseMenu(data, size) || (size > 0 && map_layout::which(data, static_cast<size_t>(size)) != map_layout::Screen::None)) {
        BuildFn build = g_hub ? g_hub->build : nullptr;
        const uint8_t* built = nullptr;
        int builtSize = 0;
        if (build && build(data, size, &built, &builtSize) && built)
            return g_readDocument(context, out, built, builtSize, ext, x);
    }
    g_readDocument(context, out, data, size, ext, x);
}

uint8_t __fastcall uiEvent(void* manager, uint32_t channel, const uint32_t* payload) {
    if (payload != nullptr && channel == pm::kChannel) {
        DecodeFn decode = g_hub ? g_hub->decode : nullptr;
        if (decode && decode(channel, payload)) return 1;  // ours: the game never sees it
    }
    return g_uiEvent(manager, channel, payload);
}

bool bytesAre(const uint8_t* at, const uint8_t* want, size_t n) {
    __try {
        return std::memcmp(at, want, n) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool hook(uint8_t* base, uintptr_t rva, const uint8_t* bytes, size_t n, void* detour, void** original,
          const char* what) {
    uint8_t* target = base + rva;
    if (!bytesAre(target, bytes, n)) {
        say("pause menu: off: %s (game+0x%llX) is not what build 1.0.2.1 has there (another mod may hook it)", what,
            static_cast<unsigned long long>(rva));
        return false;
    }
    MH_STATUS s = MH_CreateHook(target, detour, original);
    if (s == MH_OK) s = MH_EnableHook(target);
    if (s != MH_OK) {
        say("pause menu: off: cannot hook %s: %s", what, MH_StatusToString(s));
        MH_RemoveHook(target);
        return false;
    }
    return true;
}

}  // namespace

bool start(uintptr_t gameBase, uint32_t build, LogFn log, Hooks hooks) {
    g_log = log;
    if (build != kBuild) {
        say("pause menu: off: this game build (%u) is not 1.0.2.1", build);
        return false;
    }
    if (GetModuleHandleW(L"modsdk.dll")) {
        g_modsdkSaid = true;
        say("pause menu: off: modsdk.dll is in the game and hooks the pause menu itself (its Mods entry stays)");
        return false;
    }
    g_hooks = std::move(hooks);
    bool made = false;
    Hub* hub = findHub(made);
    if (!hub || hub->magic != kHubMagic || hub->version != kHubVersion) {
        say("pause menu: off: %s", hub ? "an older client in this game holds the pause menu" : "no shared table");
        return false;
    }
    if (!made && hub->owner) {
        // A copy before us hooked and stays in memory (a loader's reload): its hooks now call us.
        hub->owner = selfModule();
        hub->decode = ourDecode;
        hub->build = ourBuild;
        g_hub = hub;
        g_on = true;
        say("pause menu: on: taken over from the vimp.asi loaded before (still in memory)");
        return true;
    }
    g_hub = hub;
    MH_STATUS s = MH_Initialize();
    if (s != MH_OK && s != MH_ERROR_ALREADY_INITIALIZED) {
        say("pause menu: off: %s", MH_StatusToString(s));
        return false;
    }
    auto* base = reinterpret_cast<uint8_t*>(gameBase);
    g_base = base;
    // The event hook first: an entry the game shows must have its events taken.
    if (!hook(base, kUiEvent, kUiEventBytes, sizeof kUiEventBytes, reinterpret_cast<void*>(uiEvent),
              reinterpret_cast<void**>(&g_uiEvent), "the interface event post"))
        return false;
    if (!hook(base, kReadDocument, kReadDocumentBytes, sizeof kReadDocumentBytes, reinterpret_cast<void*>(readDocument),
              reinterpret_cast<void**>(&g_readDocument), "the in-memory document reader")) {
        MH_DisableHook(base + kUiEvent);
        MH_RemoveHook(base + kUiEvent);
        return false;
    }
    hub->owner = selfModule();
    hub->decode = ourDecode;
    hub->build = ourBuild;
    g_hooked = true;
    g_on = true;
    say("pause menu: on: Escape shows VI:MP's entries after Settings");
    return true;
}

bool on() { return g_on; }

void stop() {
    if (!g_on.exchange(false)) return;
    // Our functions out of the hub first: the game's own menu from now on (until a next copy takes it).
    if (g_hub && g_hub->owner == selfModule()) {
        g_hub->build = nullptr;
        g_hub->decode = nullptr;
        g_hub->owner = nullptr;
    }
    // Unloading for real: hooks we made go with our code (a copy that took over then has none; it says so on the
    // next reload, where it hooks again).
    // Only our two: the client's other MinHook hooks (playerbones.h) are not ours to take away.
    if (g_hooked) {
        for (uintptr_t rva : {kUiEvent, kReadDocument}) {
            MH_DisableHook(g_base + rva);
            MH_RemoveHook(g_base + rva);
        }
        g_hooked = false;
    }
}

}  // namespace pausemenu
