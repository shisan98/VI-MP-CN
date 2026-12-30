// concore_test: concore.h (the F8 console's lines, words, on/off values, Tab and resmon's text), no game.
#include "concore.h"
#include "contoolbar.h"
#include "perfstats.h"

#include <chrono>
#include <cstdio>
#include <thread>

static int g_fail = 0;
static void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_fail;
}

#define CHECK(x) check((x), #x)

int main() {
    using namespace concore;
    check(levelOf("script error: [x] boom") == ERR && levelOf("download FAILED") == ERR, "errors by their words");
    check(levelOf("phone: cannot keep the key") == WARN && levelOf("Access denied for command x.") == WARN, "warnings");
    check(levelOf("scripts: started chat (1 scripts)") == INFO, "the rest is plain");
    {
        Log log(3);
        check(log.last() == 0 && log.since(0).empty() && log.first() == 1, "an empty log");
        for (const char* s : {"a", "b", "c", "d"}) log.push(s);
        auto t = log.since(0);
        check(log.size() == 3 && t.size() == 3 && t.front().text == "b" && t.back().text == "d", "keeps the newest");
        check(log.last() == 4 && t.back().seq == 4, "line numbers go on");
        auto s = log.since(3);
        check(s.size() == 1 && s[0].text == "d" && log.since(4).empty() && log.first() == 2, "only what is new");
        check(t.back().at > 0 && !t.back().own, "each line has its time");
        log.clear();
        check(log.size() == 0 && log.last() == 4 && log.first() == 5, "cleared, numbers kept");
    }
    {
        Log log(100000);
        std::thread a([&] { for (int i = 0; i < 20000; ++i) log.push("a"); });
        std::thread b([&] { for (int i = 0; i < 20000; ++i) log.push("b"); });
        for (int i = 0; i < 1000; ++i) log.since(log.last() > 30 ? log.last() - 30 : 0);
        a.join();
        b.join();
        check(log.size() == 40000 && log.last() == 40000, "several threads at once");
    }
    {
        Log log(5);
        log.push("> say ready", TYPED);
        log.pushClientLog("net: cannot send");
        log.pushClientLog("nui: callback failed");
        log.push("command denied", WARN);
        log.push("command error", ERR);
        log.push("ready", REPLY);
        auto shown = log.tail(10);
        check(shown.size() == 4 && shown[0].level == TYPED && shown[1].level == WARN
            && shown[2].level == ERR && shown[3].level == REPLY,
            "raw vimp.log is opt-in regardless of severity; command outcomes stay visible");
        check(log.tail(10, 0, true)[0].text == "net: cannot send"
            && log.tail(10, 0, true)[1].text == "nui: callback failed",
            "client log opt-in exposes raw engine and NUI lines");
        for (int i = 0; i < 20; ++i) log.pushClientLog("net: sent 20 packets");
        check(log.size() == 4 && log.tail(1, 1)[0].text == "command error",
            "client log spam cannot evict commands and replies");
        check(log.size(true) == 5 && log.tail(1, 0, true)[0].text == "net: sent 20 packets",
            "opt-in feed retains client diagnostics");
        log.clear();
        check(log.size() == 0 && log.size(true) == 0, "clear clears both histories");
        check(find("console_log"), "client log command can complete");
        contoolbar::State menu;
        menu.select(3);
        while (std::string(menu.item(menu.row).label) != "Show client log") menu.nextRow(1);
        check(std::string(menu.activate()) == "console_log toggle", "Tools menu toggles the client log");
    }
    check(saidLevel("error: boom") == ERR && saidLevel("[ERROR] no money") == ERR && saidLevel("Error") == ERR, "a script's errors");
    check(saidLevel("warning: slow") == WARN && saidLevel("[Warn] slow") == WARN, "a script's warnings");
    check(saidLevel("no error here") == INFO && saidLevel("errors: 0") == INFO && saidLevel("") == INFO, "a script's plain lines");
    check(saidLevel("^1no money^7") == ERR && saidLevel("^3slow") == WARN && saidLevel("^2error: x") == ERR && saidLevel("^5hello") == INFO,
          "a script's colour codes");
    {
        std::vector<Colour> c;
        check(takeColours("^1no^7 money ^x 2^", c) == "no money ^x 2^" && c.size() == 2 && c[0].at == 0 && c[0].code == '1' && c[1].at == 2 &&
                  c[1].code == '7', "colour codes out, and where they were");
        check(takeColours("a^1^2b", c) == "ab" && c.size() == 1 && c[0].code == '2', "the last of two codes counts");
        // What is drawn: each run of a row with its code (0: the line's own colour).
        Log log;
        View v;
        v.layout(9, 9, 1, [](uint32_t) { return 1.0f; });
        auto runs = [&](size_t n) {
            std::string out;
            for (const View::Shown& s : v.shown(n)) {
                const std::string& t = s.entry->rows[s.row].text;
                for (size_t i = 0, next = 0; i < t.size(); i = next) {
                    const char code = View::colourAt(s, i, next);
                    out += std::string(1, code ? code : '-') + "(" + t.substr(i, next - i) + ")";
                }
                out += "|";
            }
            return out;
        };
        log.push("[a] ^2Dep\t^3$2 ^7for you", INFO);
        v.sync(log);
        check(runs(9) == "-([a] )2(Dep  )|2( )3($2 )7(for)|7(you)|", "colours go on over the rows");
        log.clear();
        log.push("> say ^1hi", TYPED, true);
        v.sync(log);
        check(runs(9) == "-(> say)|-(^1hi)|", "what was typed is shown as typed");
        log.clear();
        v.layout(200, 200, 1, [](uint32_t) { return 1.0f; });
        log.push("^4me {\"a\":\"^1x\"} end", INFO);
        v.sync(log);
        check(runs(9) == "4(me {\"a\":\"x\"} end)|", "an object keeps the colour before it");
    }
    check(levelOf("nui: [hud] unhandled rejection: x") == ERR && levelOf("nui: [hud] Uncaught x") == ERR, "a page's uncaught errors");
    {
        auto one = [](uint32_t) { return 1.0f; };
        auto said = [&](const std::string& s, float first, float rest) {
            std::string out;
            for (const TextRow& r : wrap(s, first, rest, one)) out += (out.empty() ? "" : "|") + r.text + (r.more ? "+" : "");
            return out;
        };
        check(said("one two three", 20, 20) == "one two three", "a line that fits");
        check(said("one two three", 8, 8) == "one two|three", "cut between words");
        check(said("one two three four", 13, 5) == "one two three|four", "the rows after the first are narrower");
        check(said("abcdefghij", 4, 3) == "abcd|efg|hij", "a long word cut anywhere");
        check(said("ab\xc3\xa9\xc3\xa9z", 3, 3) == "ab\xc3\xa9|\xc3\xa9z", "letters kept whole");
        check(said("boom\n  at a\n  at b", 20, 20) == "boom|  at a+|  at b+", "a stack, a row each");
        check(said("a\n\nb", 9, 9) == "a|+|b+" && said("", 9, 9) == "", "empty rows");
        std::string all;
        for (const TextRow& r : wrap(std::string(3000, 'x') + "y", 7, 5, one)) all += r.text;
        check(all == std::string(3000, 'x') + "y", "nothing is lost");
    }
    {
        const Filter f = filterOf("  ERRORS  Shop pay ");
        check(f.level == ERR && f.text == "shop pay" && f.on(), "filter errors shop pay");
        check(filterOf("warnings").level == WARN && filterOf("shop errors").level == INFO && filterOf("shop errors").text == "shop errors", "filter words");
        check(!filterOf("  ").on(), "filter alone: every line");
    }
    {
        auto one = [](uint32_t) { return 1.0f; };
        auto texts = [](View& v, size_t n) {
            std::string out;
            for (const View::Shown& s : v.shown(n)) out += (out.empty() ? "" : "|") + s.entry->rows[s.row].text;
            return out;
        };
        Log log(6);
        View v;
        v.layout(5, 5, 1, one);
        v.sync(log);
        check(texts(v, 3).empty(), "nothing to show");
        for (const char* s : {"a", "bb bb bb", "c", "d"}) log.push(s, INFO);
        v.sync(log);
        check(texts(v, 3) == "bb|c|d" && texts(v, 9) == "a|bb bb|bb|c|d", "the newest rows");
        v.scroll(1);
        check(texts(v, 3) == "bb bb|bb|c" && v.scrolled() == 1, "scrolled back a row");
        log.push("e", INFO);
        v.sync(log);
        check(texts(v, 3) == "bb bb|bb|c" && v.scrolled() == 2, "what is read stays in place");
        v.scroll(50);
        check(texts(v, 3) == "a|bb bb|bb" && v.scrolled() == 3, "stops at the start");
        v.toEnd();
        v.pick(1, 2);
        check(v.pickedText() == "e" && v.scrolled() == 0, "picks the newest first");
        v.pick(3, 2);
        check(v.pickedText() == "bb bb bb" && texts(v, 2) == "bb bb|bb", "and goes to it");
        v.pick(5, 2);
        check(v.pickedText() == "a", "stays on the oldest");
        v.pick(-9, 2);
        check(v.picked() == 0, "past the newest: none");
        v.toEnd();
        log.push("shop money", ERR);
        log.push("shop slow", WARN);
        v.sync(log);
        v.filter(filterOf("shop"));
        check(texts(v, 9) == "shop|money|shop|slow" && v.found() == 2, "only the lines with the word");
        v.filter(filterOf("errors shop"));
        check(v.found() == 1, "only its errors");
        v.filter(filterOf("warnings"));
        check(v.found() == 2, "warnings are with the errors");
        log.push("help", REPLY, true);
        log.push("plain", INFO);
        v.sync(log);
        check(v.found() == 3 && texts(v, 1) == "help", "an answer asked for since is shown");
        v.filter({});
        check(v.found() == 6, "every line again");
        log.clear();
        v.sync(log);
        check(v.found() == 0 && texts(v, 3).empty(), "cleared");
        log.push("^1x^7\r\n\ty\n", INFO);
        v.sync(log);
        check(texts(v, 9) == "x|    |y" || texts(v, 9) == "x|    y", "codes, tabs and line ends");
    }
    {
        auto tree = [](const std::string& s) {
            std::string out;
            for (const Node& n : readTree(s))
                out += std::string(n.depth, '.') + s.substr(n.key, n.keyEnd - n.key) + "=" + (n.kind ? sized(n) : s.substr(n.at, n.end - n.at)) + " ";
            return out;
        };
        check(tree(R"([hud] Test: {"money":250,"items":["a","b"]} end)") == "={2} .money=250 .items=[2] ..=\"a\" ..=\"b\" ", "an object in a line");
        check(tree("{ a: 'x, }', b: [Circular], c: Map(1) { 'k' => 1, 'l' => 2 }, d: f(1, 2) }") ==
                  "={4} .a='x, }' .b=[Circular] .c=Map(1) { 'k' => 1, 'l' => 2 } .d=f(1, 2) ", "what a script prints");
        check(tree("{\n  \"a\" : 1,\n  \"b\" : {}\n}") == "={2} .a=1 .b={0} ", "over several rows");
        check(tree("{\"a\":1} [1, 2]") == "={1} .a=1 =[2] .=1 .=2 ", "two in a line");
        check(tree(R"({"a":"say \"hi\" {"})") == R"(={1} .a="say \"hi\" {" )", "quotes in a text");
        for (const char* s : {"[shop] opened", "[ERROR] no money", "took [5] ms", "[10:20:30] hello", "[a, b]", "{}", "[]", "a { b", "{a:1", "function() { return a; }",
                              "{ a 1 }", "[1, 2", "}{", "{\"a\":}", "stack traceback: [C]: in function 'error'"})
            check(readTree(s).empty(), s);
        const std::string cut = "{\"a\":1,\"long\":\"" + std::string(1200, 'x');
        check(readTree(cut).size() == 3 && readTree(cut)[0].end == cut.size(), "an object cut by the limit");
        const auto t0 = std::chrono::steady_clock::now();
        for (const std::string& s : {std::string(16384, '['), std::string(16384, '{'), [] { std::string r; for (int i = 0; i < 4000; ++i) r += "[1,{"; return r; }(),
                                     [] { std::string r; for (int i = 0; i < 4000; ++i) r += "{a:["; return r; }(), std::string(16384, '"')})
            readTree(s);
        check(std::chrono::steady_clock::now() - t0 < std::chrono::milliseconds(500), "odd text does not hold the game");
        const std::string s = R"({"name":"Alex","job":{"a":1},"items":[1,2],"none":{},"text":")" + std::string(60, 'y') + R"("})";
        check(preview(s, readTree(s), 0, 500) == s, "a short object as it is");
        check(preview(s, readTree(s), 0, 70) == "{name: \"Alex\", job: {1}, items: [2], none: {}, \xE2\x80\xA6}", "a long one in short");
        check(cutTo("ab\xc3\xa9", 3) == "ab" && cutTo("ab\xc3\xa9", 4) == "ab\xc3\xa9", "cut between letters");
    }
    {
        Log log;
        View v;
        v.layout(200, 200, 2, [](uint32_t) { return 1.0f; });
        auto texts = [&](size_t n) {
            std::string out;
            for (const View::Shown& s : v.shown(n)) out += (out.empty() ? "" : "|") + s.entry->rows[s.row].text;
            return out;
        };
        log.push("before", INFO);
        log.push(R"(me {"job":{"name":"police"},"cash":5})", INFO);
        log.push("after", INFO);
        v.sync(log);
        v.pick(1, 9);
        check(v.pickedFold() == View::FLAT, "a line without an object");
        v.turn(9);
        v.pick(1, 9);
        check(v.pickedFold() == View::CLOSED, "a line with one");
        v.turn(9);
        check(v.pickedFold() == View::OPEN && texts(9) == R"(before|me {"job":{"name":"police"},"cash":5}|job: {"name":"police"}|cash: 5|after)", "opened");
        v.pick(-1, 9);
        check(v.pickedText() == R"({"name":"police"})" && v.pickedFold() == View::CLOSED, "into the object");
        v.turn(9);
        check(texts(4) == R"(job: {1}|name: "police"|cash: 5|after)", "an object in the object");
        v.pick(-1, 9);
        check(v.pickedText() == "police" && v.pickedFold() == View::FLAT, "a text is copied without its quotes");
        v.pick(-1, 9);
        check(v.pickedText() == "5", "the next value");
        v.pick(-1, 9);
        check(v.pickedText() == "after", "out of the object");
        v.pick(1, 9);
        check(v.pickedText() == "5", "back in from below");
        v.pick(3, 9);
        check(v.pickedText() == R"(me {"job":{"name":"police"},"cash":5})", "the line is copied whole");
        v.turn(2);
        check(texts(9).find("cash: 5") == std::string::npos && v.pickedFold() == View::CLOSED, "closed");
        v.toEnd();
        std::string many = "{\"k0\":0";
        for (int i = 1; i < 50; ++i) many += ",\"k" + std::to_string(i) + "\":" + std::to_string(i);
        log.push(many + "}", INFO);
        v.sync(log);
        v.pick(1, 5);
        v.turn(5);
        check(texts(5).find("|k3: 3") != std::string::npos && texts(5).find("|k4: 4") == std::string::npos, "a long object is shown from its start");
        v.pick(-5, 5);
        check(v.pickedText() == "4" && texts(1) == "k4: 4", "the view follows the value picked");
        log.clear();
        v.sync(log);
        check(v.picked() == 0 && texts(5).empty(), "cleared while open");
    }
    {
        Log log;
        for (int i = 0; i < 600; ++i) log.push(std::string(16384, 'x'), INFO);
        check(log.size() <= Log::kMaxBytes / 16384 && log.size() > 200 && log.last() == 600, "very long lines do not fill the memory");
    }
    auto w = words("  set   tag_range  80 ");
    check(w.size() == 3 && w[0] == "set" && w[2] == "80", "words");
    check(rest("say  hola a  todos") == "hola a  todos" && rest("help") == "" && rest("  x y") == "y", "what follows");
    check(onOff("1") == 1 && onOff("On") == 1 && onOff("off") == 0 && onOff("NO") == 0 && onOff("2") == -1, "on and off");
    {
        std::vector<std::string> all = {"debug", "debug", "clear", "clearworld", "cmdlist", "resmon"};
        auto m = matches("CL", all);
        check(m.size() == 2 && m[0] == "clear" && m[1] == "clearworld", "what fits, sorted");
        check(matches("de", all).size() == 1, "each once");
        check(shared(m) == "clear" && shared({"cmdlist", "clear"}) == "c" && shared({}).empty(), "the start they share");
    }
    check(find("resmon") && find("ents")->kind == TEST && !find("nothing"), "the console's commands");
    {
        std::vector<Row> r = {{"b", 0.1f, 0, 1}, {"a", 0.1f, 0, 1}, {"c", 2.0f, 0, 1}};
        sortRows(r);
        check(r[0].name == "c" && r[1].name == "a" && r[2].name == "b", "busiest first, then by name");
    }
    {
        // As server/proto's resmon_round_trip_and_layout builds it: chat 0.5 / 0.25 / 312, x 0 / 0 / 90.
        std::vector<uint8_t> b = {0, 2, 0, 4, 0, 'c', 'h', 'a', 't'};
        auto put = [&](const void* p) { const uint8_t* q = static_cast<const uint8_t*>(p); b.insert(b.end(), q, q + 4); };
        float half = 0.5f, quarter = 0.25f, zero = 0;
        uint32_t kb1 = 312, kb2 = 90;
        put(&half); put(&quarter); put(&kb1);
        b.insert(b.end(), {1, 0, 'x'});
        put(&zero); put(&zero); put(&kb2);
        uint8_t st = 9;
        std::vector<Row> rows;
        check(readResmon(b.data(), b.size(), st, rows) && st == 0 && rows.size() == 2 && rows[0].name == "chat" &&
                  rows[0].ms == 0.5f && rows[0].peakMs == 0.25f && rows[0].kb == 312 && rows[1].name == "x" && rows[1].kb == 90,
              "a resmon answer");
        check(!readResmon(b.data(), b.size() - 1, st, rows), "cut short");
        b.push_back(0);
        check(!readResmon(b.data(), b.size(), st, rows), "bytes left over");
        const uint8_t denied[] = {1, 0, 0};
        check(readResmon(denied, 3, st, rows) && st == 1 && rows.empty(), "denied, no rows");
    }
    check(memText(312) == "312 KiB" && memText(1536) == "1.5 MiB", "memory");
    check(msText(0) == "0 ms" && msText(0.004f) == "<0.01 ms" && msText(1.234f) == "1.23 ms", "times");
    {
        using contoolbar::State;
        using contoolbar::Layout;
        using contoolbar::menuCount;
        const Layout l(10, 10, 1000, 20, 10);
        check(l.header(0).x == 10 && l.header(1).x == 110 && l.header(1).w == 80, "each name takes its letters");
        check(l.entry(1, 0).x == l.header(1).x && l.entry(1, 1).y == 50, "a menu opens under its name");
        const Layout tight(10, 10, 110, 20, 10);
        bool inside = tight.header(menuCount - 1).x + tight.header(menuCount - 1).w <= 120.5f;
        for (int m = 0; m < menuCount; ++m) inside = inside && tight.entry(m, 0).x >= 10 && tight.entry(m, 0).x + tight.entry(m, 0).w <= 120.5f;
        check(inside, "the bar and its menus fit a narrow window");
        std::string names;
        bool known = true, marks = true;
        const std::vector<std::string> elsewhere = {"cl_drawfps", "cl_drawperf", "perfgraph", "netgraph", "debug", "prompt_debug", "ping"};
        for (const contoolbar::Menu& m : contoolbar::menus) {
            names += std::string(names.empty() ? "" : " ") + m.label;
            for (int i = 0; i < m.count; ++i) {
                if (!m.items[i].command) continue;
                const std::string first = words(m.items[i].command)[0];
                known = known && (find(first) || std::find(elsewhere.begin(), elsewhere.end(), first) != elsewhere.end());
                marks = marks && !(m.items[i].check && contoolbar::unfinished(m.items[i].command));
            }
        }
        check(names == "Overlays Launch Quit Tools Game", "FiveM's menus, in its order");
        check(known && marks, "every menu command is one the console has");
        check(contoolbar::unfinished("connect ") && !contoolbar::unfinished("ping") && !contoolbar::unfinished(nullptr), "commands to finish by typing");
        State toolbar;
        toolbar.select(contoolbar::quitMenu);
        check(!toolbar.activate() && toolbar.confirming && toolbar.row == 0, "Quit first opens confirmation with Cancel selected");
        check(!toolbar.activate() && toolbar.menu == -1, "Enter on the default Cancel never quits");
        toolbar.select(contoolbar::quitMenu);
        toolbar.activate();
        toolbar.nextRow(1);
        const char* exit = toolbar.activate();
        check(exit && std::string(exit) == "quit" && toolbar.menu == -1, "Quit requires confirmed second action");
        toolbar.nextMenu(-1);
        check(toolbar.menu == menuCount - 1, "left wraps to the last menu");
        toolbar.nextMenu(1);
        check(toolbar.menu == 0, "and right to the first");
        toolbar.reset();
        const float x = l.header(3).x + 5, row0 = 35, row1 = 55;  // Tools
        toolbar.pointer(l, x, 20, true, true);
        toolbar.pointer(l, x, 20, false, true);
        check(toolbar.menu == -1, "mouse held before opening cannot activate");
        toolbar.pointer(l, x, 20, true, true);
        toolbar.pointer(l, x, 20, false, true);
        check(toolbar.menu == 3 && toolbar.hit(l, x, row0) == menuCount, "mouse opens the Tools menu");
        toolbar.pointer(l, x, row0, true, true);
        toolbar.pointer(l, x, row0, true, false);
        check(!toolbar.pointer(l, x, row0, false, true) && toolbar.menu == 3, "foreground loss cancels pending click");
        toolbar.pointer(l, x, row0, true, true);
        check(!toolbar.pointer(l, x, row1, false, true) && toolbar.menu == 3, "drag to another action does not execute");
        toolbar.pointer(l, x, row0, true, true);
        const char* clicked = toolbar.pointer(l, x, row0, false, true);
        check(clicked && std::string(clicked) == "nui_devtools", "same-entry click uses existing DevTools command");
        toolbar.select(3);
        toolbar.pointer(l, x, row1, false, true);
        check(toolbar.row == 1, "the row pointed at lights");
        toolbar.nextRow(1);
        toolbar.pointer(l, x, row1, false, true);
        check(toolbar.row == 2, "a still pointer leaves the arrows alone");
        toolbar.pointer(l, l.header(0).x + 5, 20, false, true);
        check(toolbar.menu == 0, "with a menu open, pointing at another opens it");
        toolbar.pointer(l, 900, 400, true, true);
        check(toolbar.menu == -1, "a click outside closes it");
        toolbar.pointer(l, 900, 400, false, true);
        toolbar.pointer(l, x, 20, false, true);
        check(toolbar.menu == -1, "with none open, pointing opens nothing");
        contoolbar::Pointer p;
        p.step(400, 300, true, 50, 50, 800, 600);
        check(p.x == 400 && p.y == 300, "the pointer opens where Windows' cursor is, without motion from before");
        p.step(410, 290, true, 9, -9, 800, 600);
        check(p.x == 410 && p.y == 290, "a cursor the game shows is followed, not the raw motion");
        p.step(410, 290, false, -30, 15, 800, 600);
        check(p.x == 380 && p.y == 305, "raw motion moves it while the game hides and holds the cursor");
        p.step(400, 300, false, 0, 0, 800, 600);
        check(p.x == 380 && p.y == 305, "a warp back to the centre does not move it");
        p.step(400, 300, false, -5000, -5000, 800, 600);
        check(p.x == 0 && p.y == 0, "it stays in the game's window");
        p.reset();
        p.step(400, 300, false, 0, 0, 800, 600);
        p.step(390, 310, false, 0, 0, 800, 600);
        check(p.x == 390 && p.y == 310, "with no raw motion a hidden cursor's own steps move it");
    }
    {
        // The performance overlays' numbers (perfstats.h).
        using namespace perfstats;
        CHECK(ceiling(58, 50) == 100 && ceiling(12, 50) == 50 && ceiling(130, 50) == 200 && ceiling(-1, 10) == 10);
        CHECK(say(-1, "%.0f%%") == "-" && say(61.4f, "%.0f%%") == "61%");
        Series s;
        for (int i = 0; i < 200; ++i) s.push(static_cast<float>(i));
        CHECK(s.v.size() == kReadings && s.last() == 199 && s.peak() == 199);

        Pings p;
        CHECK(p.loss(1000) == -1);
        for (uint64_t t = 1000; t < 11000; t += 1000) {  // one a second, one of ten lost
            p.sent(t, false);
            if (t != 4000) CHECK(p.answered(t, t + 40));
        }
        CHECK(p.rtt == 40 && p.jitter == 0);
        CHECK(p.loss(13000) == 10);
        p.sent(13000, true);
        CHECK(p.loss(13100) == 10);            // still on its way: not lost yet
        CHECK(!p.answered(13000, 13080));      // an extra one is not the clock's
        CHECK(p.rtt == 40 && p.jitter == 0);   // the best of the last five
        for (uint64_t t = 13010; t < 13050; t += 10) {
            p.sent(t, true);
            p.answered(t, t + 80);
        }
        CHECK(p.rtt == 80 && p.jitter == 5);
        p.sent(13070, true);
        p.answered(13070, 13060);              // sent after the frame began: no time at all, never negative
        CHECK(p.rtt == 0);
        CHECK(p.answered(4000, 13100));        // late after all: no longer lost
        CHECK(p.loss(13200) == 0);
        CHECK(p.answered(4000, 13200));        // a repeated answer changes nothing
        CHECK(p.loss(60000) == -1);            // nothing sent lately: not known
        p.reset();
        CHECK(p.rtt == -1 && p.pings.empty());
    }
    std::printf(g_fail ? "%d FAILED\n" : "all passed\n", g_fail);
    return g_fail ? 1 : 0;
}
