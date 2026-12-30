// The libraries a client script's Lua state gets (see script_sandbox.cpp). Free of the game, so that
// script_guard_test.cpp can test it with only the Lua library.
#pragma once

#include <cstddef>

struct lua_State;

namespace script_sandbox {

// Opens the allowed libraries in a fresh state and takes away the rest:
//   base (no dofile, loadfile; `load` reads text only), coroutine, table, string (no dump), math, utf8,
//   os with only clock, date, time and difftime, debug with only traceback.
// No io, no package or require, no ffi.
void open(lua_State* L);

// What the Lua states that share it hold together, and the most they may. Past it a script gets Lua's "not enough memory"
// error, as it would with the PC's memory gone, and the PC keeps its own.
struct Memory {
    size_t used = 0;
    size_t limit = size_t{1024} << 20;  // as the scripts' JavaScript (js.cpp)
};
// Counts what `L` takes from now on in `m`, which must outlive it.
void limitMemory(lua_State* L, Memory& m);

}  // namespace script_sandbox
