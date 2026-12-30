// Ends a resource's Lua that does not come back: an endless loop would hold the game's script thread, and with it the
// game, for ever. JavaScript has the same limit (js.cpp).
//
// Counting instructions would slow every script down, so nothing is counted: a thread of ours looks a few times a second,
// and when one call from the game has used the processor for kLimitMs it stops the script thread for a moment and sets
// Lua's debug hook on the state that runs, as a signal handler may (ldebug.c). The hook raises an error on every
// instruction, so a pcall inside the loop cannot go on with it either, until the call or the coroutine is left.
//
// Coroutines have their own hook, so the state that runs has to be known: coroutine.resume and coroutine.wrap are
// wrapped for that. A coroutine that was ended leaves the others of its call a fresh limit, kPardons times.
//
// What it cannot end: one library call that never comes back (a hostile string pattern) and a loop inside a __gc
// metamethod, where Lua runs no hooks.
#pragma once

#include <cstdint>

struct lua_State;

namespace script_watch {

constexpr uint32_t kLimitMs = 10000;
constexpr int kPardons = 3;

// Wraps the coroutine library of `L`; after script_sandbox::open.
void open(lua_State* L);

// lua_pcall without a message handler, watched. On the script thread only; calls may nest.
int call(lua_State* L, int nargs, int nresults);

// For the test.
void limit(uint32_t ms);

}  // namespace script_watch
