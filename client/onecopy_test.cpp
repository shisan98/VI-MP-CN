// onecopy.h without the game. Exit 0: all passed.
#include "onecopy.h"

int main() {
    using namespace onecopy;
    int n = 0, bad = 0;
    auto check = [&](bool ok, const char* what) {
        ++n;
        if (!ok) ++bad, std::printf("FAILED: %s\n", what);
    };
    const DWORD pid = GetCurrentProcessId();
    const std::string name = markName(pid);
    HANDLE first = nullptr, second = nullptr, other = nullptr;
    check(take(name, first) && first, "the first copy has the game");
    check(!take(name, second) && !second, "a second one does not");
    check(take(markName(pid + 1), other), "another game is another matter");
    check(!laterCame(pid), "no word of a later copy yet");
    check(take(laterName(pid), second), "it leaves word");
    check(laterCame(pid), "the first one hears it");
    CloseHandle(first);
    first = nullptr;
    check(take(name, first), "once it is gone the game is free");
    for (HANDLE h : {first, second, other})
        if (h) CloseHandle(h);
    std::printf("onecopy_test: %d checks, %d failed\n", n, bad);
    return bad ? 1 : 0;
}
