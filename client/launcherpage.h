// launcherpage.h: the launcher's page in the game (F2).
//
// It is the launcher's own page, not a copy: `vimp ingame` (cli/src/ingame.rs) runs it with the launcher's code in a
// window off the screen, and its picture is drawn in the game's frame over everything, as the resources' pages are
// (nui_surface.h: Source::Launcher). While it is open the keyboard and the mouse are its own.
//
// No server can open, read or use it. It is a program and a browser of its own, apart from the one that has the
// resources' pages, and the only way to talk to it is the pair of pipes made here: no port, no name. No native, event or
// export leads here, and what a script asks of the pages' focus or cursor meanwhile waits (nuisurf::setFocus).
//
// The program is started the first time the page is opened and kept, hidden, for the next one. If it cannot run (an
// older vimp.exe, no WebView2, no drawing in the game), step() says so and settings.h opens its own menu, as before.
#pragma once
#include <windows.h>

#include <cstdint>
#include <optional>
#include <string>

namespace launcherpage {

// Opens it. `exe`: vimp.exe; `server`: the one played on, empty offline; `closeKey`: the key that closes it. False when
// it cannot be: it failed in this session already, or the program does not start.
bool open(const std::wstring& exe, const std::string& server, int closeKey, uint64_t now, void (*log)(const char*));
void close();

enum class State { Closed, Opening, Open };  // Opening: the program was asked for it, no picture yet
State state();

// Connect was pressed (twice) on the page: the game is to restart on this server.
struct Join {
    std::string addr, title, name, password;  // name: the profile's; password: empty for none
    bool known = false;                       // played on before
};

struct Step {
    bool closed = false;         // the player closed it: by its key, Escape or the ✕
    std::string failed;          // it cannot be shown, and why
    std::optional<Join> join;
};
// Every frame, on the script thread.
Step step(uint64_t now);

// The game could not restart on the server: the page says why.
void joinFailed(const std::string& why);

// vimp.dll is being unloaded. No lock of the loader is needed.
void shutdown();

}  // namespace launcherpage
