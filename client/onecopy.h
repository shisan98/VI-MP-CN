// One VI:MP to a game. A game layer that loads mods by itself, a mod that does too and VI:MP's loader could each load a
// VI:MP of another folder: Windows then runs both, both join as the same player, and the server takes each one's join for
// the other coming back. They put each other out every 8 s until neither was in the game (0.3.9 and older).
// The first to come has the game; a later one does nothing at all. onecopy_test.exe checks it.
#pragma once
#include <windows.h>

#include <cstdio>
#include <string>

namespace onecopy {

inline std::string markName(DWORD pid) {
    char name[64];
    std::snprintf(name, sizeof name, "Local\\vimp-client-%lu", static_cast<unsigned long>(pid));
    return name;
}

// True: this copy has the game, for as long as `mark` is open. Safe in DllMain. If Windows gives no mark, we go on as if alone.
inline bool take(const std::string& name, HANDLE& mark) {
    mark = CreateMutexA(nullptr, FALSE, name.c_str());
    if (!mark || GetLastError() != ERROR_ALREADY_EXISTS) return true;
    CloseHandle(mark);
    mark = nullptr;
    return false;
}

// The later copy's word to the first, which has the log: a second mark, kept open by the one that does nothing.
inline std::string laterName(DWORD pid) { return markName(pid) + "-later"; }
inline bool laterCame(DWORD pid) {
    HANDLE h = OpenMutexA(SYNCHRONIZE, FALSE, laterName(pid).c_str());
    if (!h) return false;
    CloseHandle(h);
    return true;
}

}  // namespace onecopy
