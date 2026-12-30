// The hooks of mouseblock.h: user32's GetRawInputData and GetRawInputBuffer as the game's and the layer's modules
// import them. The hooks run on whatever thread reads the mouse (VODKA: its raw-input thread, up to the mouse's
// report rate), so they only read an atomic and add to counters; every log line is written by step(), on the game's
// thread.
#include "mouseblock.h"
#include "importhook.h"

#include "importhook.h"

#include <intrin.h>
#include <psapi.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <vector>

#pragma intrinsic(_ReturnAddress)

namespace mouseblock {
namespace {

using DataFn = UINT(WINAPI*)(HRAWINPUT, UINT, LPVOID, PUINT, UINT);
using BufferFn = UINT(WINAPI*)(PRAWINPUT, PUINT, UINT);
DataFn g_realData = nullptr;
BufferFn g_realBuffer = nullptr;

void (*g_log)(const char*) = nullptr;
std::atomic<bool> g_on{false};  // the mouse is the page's: the hooks empty what the game reads

// Held back since the mouse became the page's (the hooks add, step() reads and clears).
std::atomic<uint64_t> g_reports[R_COUNT];
std::atomic<uint64_t> g_motion{0}, g_buttons{0}, g_wheel{0};
std::atomic<int> g_dx{0}, g_dy{0};  // the motion itself, for a cursor of ours (takeMotion)
// The return address of the first read of the mouse through each route (0: none yet), for one log line each.
std::atomic<uintptr_t> g_firstCaller[R_COUNT];
bool g_said[R_COUNT] = {};

std::vector<HMODULE> g_done;  // modules already looked at

int g_entries = 0;            // imports pointed at the hooks
uint64_t g_nextLook = 0;
int g_looks = 0;
std::atomic<bool> g_readerReady{false};
bool g_wasOn = false;
uint64_t g_since = 0;
std::string g_why;

// Modules whose import held another mod's hook (written on the game's thread before the entry points at ours, then
// published by the count; never changed after).
constexpr int kChains = 16;
Chain g_dataChains[kChains], g_bufferChains[kChains];
std::atomic<int> g_dataChainCount{0}, g_bufferChainCount{0};

// The entries pointed at the hooks, and what each goes back to in restore().
struct Taken {
    ULONG_PTR* at;
    ULONG_PTR hook, back;
};
std::vector<Taken> g_taken;

// A hook that calls another mod's, which reads through an import of its own we also took: only the outermost read
// (the game's) is emptied and counted; the mod's sees the report as it came.
thread_local int g_depth = 0;

void say(const char* fmt, ...) {
    if (!g_log) return;
    char line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    g_log(line);
}

void add(const Held& h) {
    for (int r = 0; r < R_COUNT; ++r)
        if (h.reports[r]) g_reports[r].fetch_add(h.reports[r], std::memory_order_relaxed);
    if (h.motion) g_motion.fetch_add(h.motion, std::memory_order_relaxed);
    if (h.dx) g_dx.fetch_add(h.dx, std::memory_order_relaxed);
    if (h.dy) g_dy.fetch_add(h.dy, std::memory_order_relaxed);
    if (h.buttons) g_buttons.fetch_add(h.buttons, std::memory_order_relaxed);
    if (h.wheel) g_wheel.fetch_add(h.wheel, std::memory_order_relaxed);
}

Held take() {
    Held h;
    for (int r = 0; r < R_COUNT; ++r) h.reports[r] = g_reports[r].exchange(0, std::memory_order_relaxed);
    h.motion = g_motion.exchange(0, std::memory_order_relaxed);
    h.buttons = g_buttons.exchange(0, std::memory_order_relaxed);
    h.wheel = g_wheel.exchange(0, std::memory_order_relaxed);
    return h;
}

void seen(int route, void* caller) {
    if (g_firstCaller[route].load(std::memory_order_relaxed)) return;
    uintptr_t none = 0;
    const uintptr_t at = caller ? reinterpret_cast<uintptr_t>(caller) : 1;
    g_firstCaller[route].compare_exchange_strong(none, at, std::memory_order_relaxed);
}

UINT WINAPI hookData(HRAWINPUT input, UINT command, LPVOID data, PUINT size, UINT headerSize) {
    const auto next = reinterpret_cast<DataFn>(nextOf(g_dataChains, g_dataChainCount.load(std::memory_order_acquire),
                                                      reinterpret_cast<uintptr_t>(_ReturnAddress()),
                                                      reinterpret_cast<uintptr_t>(g_realData)));
    ++g_depth;
    const UINT got = next(input, command, data, size, headerSize);
    if (--g_depth) return got;
    // A layer that asks with another header size (a 32-bit layout) is left alone: the offsets here are 64-bit ones.
    if (command != RID_INPUT || !data || got == static_cast<UINT>(-1) || got < sizeof(RAWINPUTHEADER) ||
        headerSize != sizeof(RAWINPUTHEADER))
        return got;
    if (static_cast<RAWINPUT*>(data)->header.dwType != RIM_TYPEMOUSE) return got;
    seen(R_RAW_DATA, _ReturnAddress());
    if (g_on.load(std::memory_order_relaxed)) {
        Held h;
        if (scrubData(data, got, h)) add(h);
    }
    return got;
}

UINT WINAPI hookBuffer(PRAWINPUT data, PUINT size, UINT headerSize) {
    const UINT bytes = data && size ? *size : 0;  // with a buffer, *size is its size
    const auto next = reinterpret_cast<BufferFn>(
        nextOf(g_bufferChains, g_bufferChainCount.load(std::memory_order_acquire),
               reinterpret_cast<uintptr_t>(_ReturnAddress()), reinterpret_cast<uintptr_t>(g_realBuffer)));
    ++g_depth;
    const UINT got = next(data, size, headerSize);
    if (--g_depth) return got;
    if (!data || !got || got == static_cast<UINT>(-1) || headerSize != sizeof(RAWINPUTHEADER)) return got;
    Held h;
    const bool on = g_on.load(std::memory_order_relaxed);
    if (scrubBuffer(data, got, bytes, h, on) > 0) {
        seen(R_RAW_BUFFER, _ReturnAddress());
        if (on) add(h);
    }
    return got;
}

std::string baseName(const wchar_t* path) {
    const wchar_t* name = wcsrchr(path, L'\\');
    name = name ? name + 1 : path;
    char out[MAX_PATH] = {};
    WideCharToMultiByte(CP_UTF8, 0, name, -1, out, sizeof out, nullptr, nullptr);
    return out;
}

std::string moduleOf(uintptr_t at) {
    HMODULE m = nullptr;
    wchar_t path[MAX_PATH] = {};
    if (at <= 1 ||
        !GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                            reinterpret_cast<LPCWSTR>(at), &m) ||
        !GetModuleFileNameW(m, path, MAX_PATH))
        return "an unknown module";
    return baseName(path);
}

// Writes `v` into an import entry.
bool put(ULONG_PTR* at, ULONG_PTR v) {
    DWORD old = 0;
    if (!VirtualProtect(at, sizeof(ULONG_PTR), PAGE_READWRITE, &old)) return false;
    *at = v;
    VirtualProtect(at, sizeof(ULONG_PTR), old, &old);
    return true;
}

// The chain of module m, made on first need: false when m already chains to another function, or there is no room.
bool chainTo(Chain* chains, std::atomic<int>& count, HMODULE m, uintptr_t next) {
    const int n = count.load(std::memory_order_relaxed);
    const auto lo = reinterpret_cast<uintptr_t>(m);
    for (int i = 0; i < n; ++i)
        if (chains[i].lo == lo) return chains[i].next == next;
    MODULEINFO mi = {};
    if (n >= kChains || !K32GetModuleInformation(GetCurrentProcess(), m, &mi, sizeof mi)) return false;
    chains[n] = Chain{lo, lo + mi.SizeOfImage, next};
    count.store(n + 1, std::memory_order_release);
    return true;
}

// Points a module's imports of `fn` at `hook`: found by name, or by user32's address when imported by ordinal.
// `via`: another mod's hook the entry held, which `hook` now calls (0: none). Returns the entries changed.
int repoint(HMODULE m, const char* fn, ULONG_PTR real, ULONG_PTR hook, Chain* chains, std::atomic<int>& count,
            HMODULE self, uintptr_t& via) {
    __try {
        auto base = reinterpret_cast<uint8_t*>(m);
        auto dos = reinterpret_cast<IMAGE_DOS_HEADER*>(base);
        if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
        auto nt = reinterpret_cast<IMAGE_NT_HEADERS*>(base + dos->e_lfanew);
        if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;
        auto& dir = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT];
        if (!dir.VirtualAddress) return 0;
        int n = 0;
        for (auto d = reinterpret_cast<IMAGE_IMPORT_DESCRIPTOR*>(base + dir.VirtualAddress); d->Name; ++d) {
            for (auto t = reinterpret_cast<IMAGE_THUNK_DATA*>(base + d->FirstThunk); t->u1.Function; ++t) {
                const ULONG_PTR held = t->u1.Function;
                if (held != real) {
                    const char* name = importhook::importName(base, *d, t);
                    if (!name || std::strcmp(name, fn) != 0) continue;
                }
                const ULONG_PTR next = nextFor(held, real, hook, importhook::inOlderClient(held, self));
                if (!next) continue;
                if (next != real) {
                    if (!chainTo(chains, count, m, next)) continue;
                    via = next;
                }
                if (!put(&t->u1.Function, hook)) continue;
                g_taken.push_back(Taken{&t->u1.Function, hook, next});
                ++n;
            }
        }
        return n;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return 0; }
}

// Looks at the process's modules: the layer's and the game's, not Windows' own, not the host's, not ours (as
// keyfilter::look in phone.h).
void look() {
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (!user32) return;
    if (!g_realData) g_realData = reinterpret_cast<DataFn>(GetProcAddress(user32, "GetRawInputData"));
    if (!g_realBuffer) g_realBuffer = reinterpret_cast<BufferFn>(GetProcAddress(user32, "GetRawInputBuffer"));
    if (!g_realData || !g_realBuffer) return;
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&hookData), &self);
    wchar_t win[MAX_PATH] = {};
    const UINT wl = GetWindowsDirectoryW(win, MAX_PATH);
    HMODULE mods[1024];
    DWORD bytes = 0;
    if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof mods, &bytes)) return;
    for (DWORD i = 0; i < bytes / sizeof(HMODULE) && i < 1024; ++i) {
        HMODULE m = mods[i];
        if (m == self) continue;
        if (std::find(g_done.begin(), g_done.end(), m) != g_done.end()) continue;
        g_done.push_back(m);
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(m, path, MAX_PATH);
        if (wl && _wcsnicmp(path, win, wl) == 0) continue;
        uintptr_t viaData = 0, viaBuffer = 0;
        const int d = repoint(m, "GetRawInputData", reinterpret_cast<ULONG_PTR>(g_realData),
                              reinterpret_cast<ULONG_PTR>(&hookData), g_dataChains, g_dataChainCount, self, viaData);
        const int b =
            repoint(m, "GetRawInputBuffer", reinterpret_cast<ULONG_PTR>(g_realBuffer),
                    reinterpret_cast<ULONG_PTR>(&hookBuffer), g_bufferChains, g_bufferChainCount, self, viaBuffer);
        if (!d && !b) continue;
        g_entries += d + b;
        if (d) g_readerReady.store(true, std::memory_order_release);
        say("mouse: a page with the cursor keeps the raw mouse from %s (%d import(s) of GetRawInputData, %d of "
            "GetRawInputBuffer)",
            baseName(path).c_str(), d, b);
        if (viaData)
            say("mouse: %s's GetRawInputData already went to %s, which the filter calls first", baseName(path).c_str(),
                moduleOf(viaData).c_str());
        if (viaBuffer)
            say("mouse: %s's GetRawInputBuffer already went to %s, which the filter calls first",
                baseName(path).c_str(), moduleOf(viaBuffer).c_str());
    }
}

}  // namespace

bool filteringMouse() {
    return g_on.load(std::memory_order_acquire) && g_readerReady.load(std::memory_order_acquire);
}

void takeMotion(int& dx, int& dy) {
    dx = g_dx.exchange(0, std::memory_order_relaxed);
    dy = g_dy.exchange(0, std::memory_order_relaxed);
}

void init(void (*log)(const char*)) { g_log = log; }

void step(bool pageHasCursor, const std::string& blockedBy, uint64_t now) {
    if (now >= g_nextLook) {
        g_nextLook = now + (++g_looks < 30 ? 2000 : 30000);  // a layer may load more modules
        look();
        if (g_looks == 30 && !g_entries)
            say("mouse: no module of the game imports GetRawInputData or GetRawInputBuffer: a page with the cursor "
                "cannot keep the camera from turning here");
    }
    for (int r = 0; r < R_COUNT; ++r) {
        const uintptr_t at = g_firstCaller[r].load(std::memory_order_relaxed);
        if (g_said[r] || !at) continue;
        g_said[r] = true;
        say("mouse: the game reads the mouse%s through %s (%s)", r == R_BUTTON_POLL ? "'s buttons" : "", routeName(r),
            moduleOf(at).c_str());
    }
    const std::string why = reason(pageHasCursor, blockedBy);
    const bool on = !why.empty();
    if (on && !g_wasOn) {
        take();  // what came in while it was the game's does not count
        g_since = now;
        g_on.store(true, std::memory_order_relaxed);
    } else if (!on && g_wasOn) {
        g_on.store(false, std::memory_order_relaxed);
        const std::string line = summary(take(), now - g_since, g_why);
        if (g_log) g_log(line.c_str());
    }
    if (on) g_why = why;
    g_wasOn = on;
}

bool hideButton(int vk, SHORT real, void* caller) {
    if (!isMouseButtonVk(vk)) return false;
    seen(R_BUTTON_POLL, caller);
    if (!real || !g_on.load(std::memory_order_relaxed)) return false;
    g_reports[R_BUTTON_POLL].fetch_add(1, std::memory_order_relaxed);
    return true;
}

void restore() {
    g_on.store(false, std::memory_order_relaxed);
    for (const Taken& t : g_taken) {
        __try {
            if (*t.at == t.hook) put(t.at, t.back);
        } __except (EXCEPTION_EXECUTE_HANDLER) {
        }
    }
    g_taken.clear();
}

}  // namespace mouseblock
