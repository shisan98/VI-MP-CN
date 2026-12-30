// joincard_test: joincard.h (the card of presentCard: its pieces, the answer, what comes late or makes no sense).
#include "joincard.h"

#include <cstdio>
#include <cstdlib>

namespace {
int g_failed = 0;
void check(bool ok, const char* what) {
    std::printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) ++g_failed;
}
constexpr uint64_t kSession = 0x1122334455667788ull;

void give(joincard::Card& c, const wire::Writer& w) { c.on(w.b.data() + 3, w.b.size() - 3, kSession); }
wire::Writer offer(uint32_t id, uint32_t size, uint16_t change, uint64_t session = kSession) {
    wire::Writer w = joincard::message(session, joincard::OFFER);
    w.put(id);
    w.put(size);
    w.put(change);
    return w;
}
wire::Writer piece(uint32_t id, uint16_t at, const std::string& s) {
    wire::Writer w = joincard::message(kSession, joincard::PIECE);
    w.put(id);
    w.put(at);
    w.b.insert(w.b.end(), s.begin(), s.end());
    return w;
}
wire::Writer got(uint32_t id, uint16_t n, uint16_t have) {
    wire::Writer w = joincard::message(kSession, joincard::GOT);
    w.put(id);
    w.put(n);
    w.put(have);
    return w;
}
}  // namespace

int main() {
    using namespace joincard;
    // The bytes proto/src/card.rs reads: VM, 27, the session, 0.
    const wire::Writer h = hello(kSession);
    check(h.b == std::vector<uint8_t>{'V', 'M', 27, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33, 0x22, 0x11, 0}, "HELLO_CARD on the wire");

    Card c;
    check(c.due(0, kSession).empty() && !c.answer("{}"), "no card: nothing to ask for, nothing to answer");
    std::string json(20500, 'x');
    give(c, offer(7, 20500, 1, 5));
    check(c.id() == 0, "another start's offer is not ours");
    give(c, offer(7, 20500, 1));
    auto ask = c.due(1000, kSession);
    check(ask.size() == 1 && ask[0].b.size() == 19 && ask[0].b[16] == 0 && ask[0].b[18] == 16, "asks for the first 16 pieces");
    check(c.due(1100, kSession).empty(), "and waits for them");
    check(c.due(1250, kSession).size() == 1, "then asks again");
    for (uint16_t i = 0; i < 16; ++i) give(c, piece(7, i, json.substr(i * 1000u, 1000)));
    ask = c.due(1251, kSession);
    check(ask.size() == 1 && ask[0].b[16] == 16 && ask[0].b[18] == 5, "the rest at once");
    give(c, piece(7, 20, json.substr(0, 1000)));
    give(c, piece(7, 21, "x"));
    give(c, piece(8, 16, json.substr(0, 1000)));
    for (uint16_t i = 16; i < 20; ++i) give(c, piece(7, i, json.substr(0, 1000)));
    check(!c.json(), "a piece of the wrong size, past the end or of another card is not taken");
    give(c, piece(7, 20, json.substr(0, 500)));
    check(c.json() && *c.json() == json, "the whole card");
    check(c.due(5000, kSession).empty(), "nothing more to ask for");

    check(!c.answer(std::string(kMaxAnswer + 1, 'a')), "an answer that is too long is not sent");
    check(c.answer(std::string(1500, 'a')) && c.answering(), "an answer");
    auto out = c.due(5000, kSession);
    check(out.size() == 2 && out[0].b.size() == 12 + 8 + 1000 && out[1].b.size() == 12 + 8 + 500, "in two pieces");
    give(c, got(7, 1, 1));
    out = c.due(5250, kSession);
    check(out.size() == 1 && out[0].b[18] == 1, "only the one the server misses goes again");
    give(c, got(7, 2, 3));
    check(c.answering(), "a GOT for another answer");
    give(c, got(7, 1, 3));
    check(!c.answering(), "the server has it");

    give(c, offer(0, 0, 2));
    check(!c.id() && !c.json(), "the card goes");
    give(c, offer(7, 20500, 1));
    check(!c.id(), "a late offer of it does not bring it back");
    give(c, offer(9, static_cast<uint32_t>(kMaxCard) + 1, 3));
    check(!c.id(), "too large a card is not taken");
    const uint8_t cut[] = {1, 2, 3};
    c.on(cut, sizeof cut, kSession);
    check(jsonString("a\"\\\n\x01") == "\"a\\\"\\\\\\u000a\\u0001\"", "text for the page");

    check(pageMessage(4294967295u, "{\"a\":1}", "s:1", true) ==
              "{\"type\":\"card\",\"id\":4294967295,\"over\":true,\"server\":\"s:1\",\"card\":\"{\\\"a\\\":1}\"}", "the page's message");
    uint32_t id = 0;
    std::string body;
    check(readSubmit("4294967295 {\"a\": 1}", id, body) && id == 4294967295u && body == "{\"a\": 1}", "the page's answer");
    check(!readSubmit("4294967296 {}", id, body) && !readSubmit("0 {}", id, body) && !readSubmit("x {}", id, body) && !readSubmit("7", id, body),
          "not an answer");
    check(!script_guard::validResourceName("vimp-join-card") && !script_guard::validResourceName("VIMP-Join-Card") &&
              script_guard::validResourceName("vimp-join-cards"), "no resource takes the page's name");

    std::printf("joincard_test: %s\n", g_failed ? "FAILED" : "all passed");
    return g_failed ? 1 : 0;
}
