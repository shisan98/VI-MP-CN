// launcherpage_test: launcherline.h (the messages between vimp.dll and `vimp ingame`), no game. cli/src/ingame.rs has the
// same cases.
#include "launcherline.h"

#include <cstdio>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using Words = std::vector<std::string>;
    const Words said{"join", "203.0.113.7:7788", "Tab\there \\t and\nthere\r", "", "Luc\xC3\xAD" "a"};
    const std::string line = launcherline::make(said);
    check(line.back() == '\n' && line.find('\n') == line.size() - 1, "a message is one line whatever it says");
    check(launcherline::parse(line) == said, "and comes whole, empty fields too");
    check(launcherline::make({"open"}) == "VIMP1\topen\n", "the line cli/src/ingame.rs reads");
    check(launcherline::parse("VIMP1\tclose\r\n") == Words{"close"}, "a line of Windows");
    check(launcherline::parse("open").empty() && launcherline::parse("VIMP1open").empty() && launcherline::parse("").empty(),
          "what a library prints is no message");
    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
