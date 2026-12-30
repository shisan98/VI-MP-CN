// nui_media_test: the player's answers to the pages that ask for the microphone or the webcam (nui_media.h).
#include "nui_media.h"

#include <cstdio>

using namespace nui_media;

static int g_bad = 0;
static void check(bool ok, const char* what) {
    if (ok) return;
    std::printf("FAILED: %s\n", what);
    ++g_bad;
}
static bool replied(Permissions& p, uint32_t request, bool allow) {
    auto r = p.takeReplies();
    return r.size() == 1 && r[0].first == request && r[0].second == allow;
}

int main() {
    std::string text;
    Permissions p;
    p.ask(1, "phone", Kind::Mic, 0);
    check(replied(p, 1, false), "no server: refused");

    p.server("a.example:7788");
    p.ask(2, "phone", Kind::Mic, 1000);
    p.ask(3, "phone", Kind::Cam, 1000);
    check(p.takeReplies().empty(), "the player is asked");
    Asking a = p.asking(1000 + kWaitMs / 2);
    check(a.resource == "phone" && a.mic && a.cam && a.id && a.left > 0.49f && a.left < 0.51f, "one ask names both devices");
    check(p.step(a.id, 1) && replied(p, 2, true), "right allows");
    a = p.asking(1000);
    check(!a.mic && a.cam, "the webcam still waits");
    check(p.step(a.id, -1) && replied(p, 3, false), "left blocks");
    check(p.asking(1000).id == 0, "nobody waits");
    check(p.changed(text) && text == "a.example:7788\tphone\tmic\tallow\na.example:7788\tphone\tcam\tblock\n", "both answers are kept");
    check(!p.changed(text), "written once");

    p.ask(4, "phone", Kind::Mic, 2000);
    check(replied(p, 4, true), "allowed before: no question");
    p.ask(5, "phone", Kind::Cam, 2000);
    check(replied(p, 5, false), "blocked before: no question");
    p.ask(6, "radio", Kind::Mic, 2000);
    check(p.takeReplies().empty(), "another resource is another question");
    p.tick(2000 + kWaitMs - 1);
    check(p.takeReplies().empty(), "still waiting");
    p.tick(2000 + kWaitMs);
    check(replied(p, 6, false), "no answer is a no");
    check(!p.changed(text), "and is not kept");
    p.ask(7, "radio", Kind::Mic, 2000 + kWaitMs + 1);
    check(replied(p, 7, false), "asked again too soon: refused in silence");
    p.ask(8, "radio", Kind::Mic, 2000 + kWaitMs + kQuietMs);
    check(p.takeReplies().empty() && p.asking(0).resource == "radio", "later it may ask again");
    p.drop("radio");
    check(p.asking(0).id == 0 && p.takeReplies().empty(), "the resource stopped: its ask goes");

    p.live("phone", true, false);
    auto rows = p.rows();
    check(rows.size() == 3 && rows[0].live && !rows[1].live && rows[0].answer == Answer::Allow && rows[1].answer == Answer::Block, "the menu's rows");
    check(!p.step(rows[0].id, 1), "nothing past allowed");
    check(p.takeRevoked().empty(), "nothing taken back yet");
    check(p.step(rows[0].id, -1), "back to ask");
    auto gone = p.takeRevoked();
    check(gone.size() == 1 && gone[0].first == "phone" && gone[0].second == Kind::Mic, "the page is told");
    check(p.changed(text) && text == "a.example:7788\tphone\tcam\tblock\n", "ask is not kept in the file");
    check(!p.step(9999, 1), "no such row");

    Permissions q;
    q.load("a.example:7788\tphone\tmic\tallow\r\nbroken\nx\ty\tscreen\tallow\nx\ty\tmic\tmaybe\n");
    q.server("b.example:7788");
    q.ask(9, "phone", Kind::Mic, 0);
    check(q.takeReplies().empty() && q.rows().size() == 1, "another server's answer does not count");
    q.clear();
    q.server("a.example:7788");
    q.ask(10, "phone", Kind::Mic, 0);
    check(replied(q, 10, true) && q.rows().size() == 1, "read back from the file, broken lines left out");
    for (uint32_t i = 0; i < kMostWaiting + 1; ++i) q.ask(100 + i, "spam", Kind::Mic, 5);
    check(replied(q, 100 + kMostWaiting, false), "a page cannot pile up asks");

    Permissions n;
    n.load("a.example:7788\tradio\tnet\tallow\n");
    n.server("a.example:7788");
    n.ask(1, "radio", Kind::Net, 0);
    check(replied(n, 1, true), "the local network is kept too");
    n.ask(2, "phone", Kind::Net, 0);
    a = n.asking(1);
    check(a.net && !a.mic && !a.cam && a.resource == "phone" && !n.ownNetwork(), "and asked for by itself");
    for (const char* own : {"127.0.0.1:7788", "localhost:7788", "10.1.2.3:1", "172.31.0.1:1", "192.168.1.186:7788", "100.64.0.1:1", "169.254.1.1:1",
                            "[::1]:7788", "[fd00::1]:7788", "[fe80::1]:7788"})
        check(onOwnNetwork(own), own);
    for (const char* far : {"185.1.2.3:7788", "172.32.0.1:1", "192.169.1.1:1", "100.128.0.1:1", "10.example.com:7788", "10.0.0.1.evil.example:1", "127.1:1",
                            "[2001:db8::1]:7788", "play.example:7788", "", "1.2.3.4.5:1", "010203.1.1.1:1"})
        check(!onOwnNetwork(far), far);

    if (!g_bad) std::puts("nui_media_test: ok");
    return g_bad ? 1 : 0;
}
