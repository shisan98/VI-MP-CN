#include "script_watch.h"

#include <windows.h>

extern "C" {
#include "lauxlib.h"
#include "lua.h"
#include "lualib.h"
}

#include <atomic>
#include <string>
#include <thread>

namespace script_watch {
namespace {

// Written by the script thread; by the watcher only while that thread is stopped.
std::atomic<uint32_t> g_limitMs{kLimitMs};
std::atomic<uint64_t> g_turn{0};             // odd while Lua runs; a new one starts the time again
std::atomic<lua_State*> g_running{nullptr};  // the state or coroutine that runs
std::atomic<bool> g_tripped{false};
std::atomic<HANDLE> g_thread{nullptr};
DWORD g_threadId = 0;
lua_State* g_base = nullptr;  // the state the innermost call() runs on
int g_depth = 0, g_pardons = 0;

void onHook(lua_State* L, lua_Debug* ar) {
    if (!g_tripped) {  // left over from a call that ended
        lua_sethook(L, nullptr, 0, 0);
        return;
    }
    const char* where = "";
    int line = 0;
    if (lua_getinfo(L, "Sl", ar) && ar->currentline > 0) {
        where = ar->short_src;
        line = ar->currentline;
    }
    const int seconds = static_cast<int>(g_limitMs / 1000);
    if (line) lua_pushfstring(L, "%s:%d: stopped: it ran for more than %d seconds", where, line, seconds);
    else lua_pushfstring(L, "stopped: it ran for more than %d seconds", seconds);
    lua_error(L);
}

void hook(lua_State* L) { lua_sethook(L, onHook, LUA_MASKCOUNT, 1); }

// The processor time the script thread has used, in ms.
uint64_t used(HANDLE thread) {
    FILETIME made, gone, kernel, user;
    if (!GetThreadTimes(thread, &made, &gone, &kernel, &user)) return 0;
    const auto ticks = [](const FILETIME& f) { return (static_cast<uint64_t>(f.dwHighDateTime) << 32) | f.dwLowDateTime; };
    return (ticks(kernel) + ticks(user)) / 10000;
}

void watch() {
    uint64_t turn = 0, since = 0, had = 0;
    for (;;) {
        Sleep(200);
        const uint64_t now = g_turn;
        if (!(now & 1) || g_tripped) {
            turn = 0;
            continue;
        }
        const HANDLE thread = g_thread;
        if (now != turn) {
            turn = now;
            since = GetTickCount64();
            had = used(thread);
            continue;
        }
        // Both clocks: a sleeping PC or a debugger is not the script's time, and neither is a game that waits.
        if (GetTickCount64() - since < g_limitMs || used(thread) - had < g_limitMs / 2) continue;
        if (SuspendThread(thread) == static_cast<DWORD>(-1)) continue;
        // Nothing here may allocate or lock: the stopped thread may hold the heap's lock.
        CONTEXT c;
        c.ContextFlags = CONTEXT_CONTROL;
        if (GetThreadContext(thread, &c) && g_turn == turn && g_running.load()) {  // returns once it has really stopped
            g_tripped = true;
            hook(g_running);
        }
        ResumeThread(thread);
    }
}

// The script thread, for the watcher; the first call starts it.
void known() {
    const DWORD id = GetCurrentThreadId();
    if (id == g_threadId) return;
    g_threadId = id;
    // The old handle stays open: the watcher may be using it, and the script thread changes once a session at most.
    g_thread = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, id);
    static bool started = false;
    if (!started) {
        started = true;
        std::thread(watch).detach();
    }
}

// Back in `L` from a coroutine or a call that may have been ended.
void back(lua_State* L) {
    g_running = L;
    if (!g_tripped) return;
    if (L == g_base && g_pardons < kPardons) {
        ++g_pardons;
        g_turn += 2;
        g_tripped = false;
        return;
    }
    hook(L);
}

// Calls the function at the bottom of the stack with the rest, `co` being what it resumes. Protected, so that
// g_running never outlives the coroutine, whatever is raised.
int resumed(lua_State* L, lua_State* co) {
    lua_State* const was = g_running;
    if (co) g_running = co;
    const int status = lua_pcall(L, lua_gettop(L) - 1, LUA_MULTRET, 0);
    back(was ? was : L);
    return status;
}

int resume(lua_State* L) {
    lua_State* co = lua_tothread(L, 1);
    lua_pushvalue(L, lua_upvalueindex(1));  // the library's own
    lua_insert(L, 1);
    if (resumed(L, co) != LUA_OK) return lua_error(L);
    return lua_gettop(L);
}

int wrapped(lua_State* L) {
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    // The library's function holds its coroutine as its first upvalue.
    if (resumed(L, lua_tothread(L, lua_upvalueindex(2))) == LUA_OK) return lua_gettop(L);
    if (lua_type(L, -1) == LUA_TSTRING) {  // the caller's place, which the library finds one level up
        luaL_where(L, 1);
        lua_insert(L, -2);
        lua_concat(L, 2);
    }
    return lua_error(L);
}

int wrap(lua_State* L) {
    lua_settop(L, 1);
    lua_pushvalue(L, lua_upvalueindex(1));
    lua_insert(L, 1);
    lua_call(L, 1, 1);
    if (!lua_getupvalue(L, -1, 1)) lua_pushnil(L);
    lua_pushcclosure(L, wrapped, 2);
    return 1;
}

}  // namespace

void open(lua_State* L) {
    lua_getglobal(L, LUA_COLIBNAME);
    lua_getfield(L, -1, "resume");
    lua_pushcclosure(L, resume, 1);
    lua_setfield(L, -2, "resume");
    lua_getfield(L, -1, "wrap");
    lua_pushcclosure(L, wrap, 1);
    lua_setfield(L, -2, "wrap");
    lua_pop(L, 1);
}

int call(lua_State* L, int nargs, int nresults) {
    lua_State *const wasRunning = g_running, *const wasBase = g_base;
    g_base = L;
    g_running = L;
    if (g_depth++ == 0) {
        known();
        g_tripped = false;
        g_pardons = 0;
        ++g_turn;
    }
    const int status = lua_pcall(L, nargs, nresults, 0);
    g_base = wasBase;
    if (--g_depth == 0) {
        ++g_turn;
        g_running = nullptr;
        if (g_tripped.exchange(false)) lua_sethook(L, nullptr, 0, 0);
    } else {
        // The caller did nothing wrong: its own time starts again, as long as pardons are left.
        lua_State* const base = g_base;
        g_base = wasRunning;
        back(wasRunning);
        g_base = base;
    }
    return status;
}

void limit(uint32_t ms) { g_limitMs = ms; }

}  // namespace script_watch
