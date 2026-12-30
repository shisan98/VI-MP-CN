// conbind_test: the F8 console's bind, unbind, exec and connect (conbind.h), no game.
#include "conbind.h"

#include <cstdio>
#include <set>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

int main() {
    using namespace conbind;
    using Strings = std::vector<std::string>;
    check(args("Bind Mouse_button \"mouse_extrabtn1\" \"do test\"") == Strings{"Bind", "Mouse_button", "mouse_extrabtn1", "do test"}, "words with quotes");
    check(args("a  \"\" \"say \\\"hi\\\"\"") == Strings{"a", "", "say \"hi\""} && args("  ").empty(), "an empty word and quotes in quotes");
    check(args("x " + quoted("a \"b\" \\ c")) == Strings{"x", "a \"b\" \\ c"}, "quoted is read back");
    check(commands("say hi; me \"a;b\" ;; ") == Strings{"say hi", "me \"a;b\""}, "a line's commands");
    check(script("\xEF\xBB\xBF# mine\r\n  debug 1\r\n// no\n\nfps 1; netgraph 1") == Strings{"debug 1", "fps 1", "netgraph 1"}, "a file's commands");
    check(fileName("mine.cfg") && fileName("Mine-2.CFG"), "a file of the folder");
    for (const char* s : {"", ".cfg", "mine", "server-keys.key", "../a.cfg", "a/b.cfg", "a\\b.cfg", "C:a.cfg", "a b.cfg", "..cfg"}) check(!fileName(s), s);

    check(address("1.2.3.4") == "1.2.3.4:7788" && address("play.example.com:30120") == "play.example.com:30120", "an address");
    check(address("vimp://connect/1.2.3.4:7788/") == "1.2.3.4:7788" && address("VIMP://1.2.3.4") == "1.2.3.4:7788", "a link");
    for (const char* s : {"", "--larp", "-x:1", ":7788", "a:", "a:0", "a:65536", "a:1x", "a b", "a\"b", "a:1:2", "a/b", "a&b", "\xC3\xB1:1"}) check(address(s).empty(), s);

    check(keyboardKey("add") == 0x6B && keyboardKey("F3") == 0x72 && keyboardKey("f24") == 0x87 && keyboardKey("m") == 'M' && keyboardKey("NUMPAD7") == 0x67,
          "keyboard names");
    check(!keyboardKey("F25") && !keyboardKey("F1x") && !keyboardKey("NUMPADX") && !keyboardKey("") && !keyboardKey("#"), "no such keys");
    check(mouseKey("mouse_extrabtn1") == 5 && !mouseKey("IOM_WHEEL_UP"), "mouse buttons");

    Binds b;
    check(b.add("Mouse_button", "mouse_extrabtn1", "do test").empty() && b.add("keyboard", "ADD", "me ~y~Checks ~w~Pulse").empty() && b.list().size() == 2,
          "FiveM's own lines");
    check(b.add("keyboard", "add", "me ~y~Checks ~w~Pulse").empty() && b.list().size() == 2, "the same twice is one");
    check(b.add("keyboard", "ADD", "+radio; say \"a;b\"").empty() && b.list().size() == 3, "another command on the same key");
    check(!b.add("pad", "A", "x").empty() && !b.add("keyboard", "NOPE", "x").empty() && !b.add("keyboard", "F3", " ; ").empty() && b.list().size() == 3,
          "what is not understood is told");
    Binds again;
    Strings bad;
    again.load(b.file() + "quit\nbind keyboard F3\n", bad);
    check(again.file() == b.file() && bad.size() == 2, "the file is read back, and only its binds");

    std::set<int> held;
    auto step = [&](bool counts) { return b.step(counts, [&](int vk) { return held.count(vk) != 0; }); };
    held = {0x6B};
    check(step(true).empty(), "a key held from before waits");
    held.clear();
    check(step(true).empty(), "let go");
    held = {0x6B};
    check(step(true) == Strings{"me ~y~Checks ~w~Pulse", "+radio", "say \"a;b\""}, "pressed: in the order bound");
    check(step(true).empty(), "once a press");
    check(step(false) == Strings{"-radio"}, "the chat opens: +radio ends");
    check(step(true).empty(), "still held after: it waits");
    held.clear();
    step(true);
    held = {0x05};
    check(step(true) == Strings{"do test"}, "a mouse button");

    check(b.remove("keyboard", "ADD").empty() && b.list().size() == 1, "unbind takes all of a key's");
    check(!b.remove("keyboard", "ADD").empty() && !b.remove("keyboard", "?").empty(), "nothing to take away");
    for (size_t i = 0; i < Binds::kMax + 5; ++i) b.add("keyboard", "F3", "say " + std::to_string(i));
    check(b.list().size() == Binds::kMax, "not without end");

    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
