// A server's streamed files (the stream/ folders of its resources) given to the game: vimp_stream.cpp.
#pragma once
#include <string>

namespace streamfiles {

// From DllMain: looks for the files and waits for the game on a thread of its own.
void start();

// 0 nothing to do, 1 waiting for the game, 2 hooked, -1 off. Safe from any thread.
int state();

// The same, from the client's script fiber every frame: binds what was found after the game started.
int sync();

// The server's streamed files changed while the game runs (KIND_STREAM_CHANGED, then `vimp stream-fetch` laid out the
// new revision in `dir`, UTF-8). Files of a name the game does not have yet go in as new entries, bound and registered
// by sync() on the game's thread, as the ones found late at start are; a model of one is made once its archetype is
// known. A file of a name already given with other bytes, and one the server no longer streams, cannot be swapped
// under the game: they wait for the next join. Only with the hook on (2).
// Writes "added<TAB>changed<TAB>removed<TAB>names of the new ones<TAB>names to join again for" into `out`.
// Returns the number added, or -1 (no hook: the game started without streamed files or could not take them).
int add(const char* dir, char* out, int outLen);

// The last line of vimp_stream.log, for vimp.log.
std::string status();

}  // namespace streamfiles
