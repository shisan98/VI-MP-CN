// The card a resource shows a player who is not let in yet (presentCard, an Adaptive Card): the network half of it.
// The server offers a card, we ask for its pieces, and the player's answer goes back until the server has it all.
// Same as proto/src/card.rs, which says what each message is; docs/PROTOCOL.md, "Cards while waiting".
//
// The card is the server's: it is only ever drawn by our own page (joincard.html), as text and form fields, never as
// HTML. Nothing here needs the game (joincard_test.cpp).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <vector>

#include "script_guard.h"
#include "wire.h"

namespace joincard {

// The page that draws it.
inline const std::string kPage(script_guard::kJoinCardPage);

constexpr size_t kPieceBytes = 1000, kMaxCard = 256 * 1024, kMaxAnswer = 16 * kPieceBytes;
constexpr size_t kMaxGet = 16;
constexpr uint64_t kRetryMs = 250;
enum : uint8_t { HELLO_CARD = 0, GET = 1, ANSWER = 2, OFFER = 3, PIECE = 4, GOT = 5 };

inline wire::Writer message(uint64_t session, uint8_t what) {
    wire::Writer w(wire::CARD);
    w.put<uint64_t>(session);
    w.put<uint8_t>(what);
    return w;
}
inline wire::Writer hello(uint64_t session) { return message(session, HELLO_CARD); }

// `s` as a JSON string, quotes included.
inline std::string jsonString(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') {
            o += '\\';
            o += static_cast<char>(c);
        } else if (c < 0x20) {
            char u[8];
            std::snprintf(u, sizeof u, "\\u%04x", c);
            o += u;
        } else {
            o += static_cast<char>(c);
        }
    }
    return o + "\"";
}

// The message that shows it. The card goes as text, for the page to parse: what a server wrote never becomes part of the
// message itself. `over`: the server's loading screen is behind it.
inline std::string pageMessage(uint32_t id, const std::string& card, const std::string& server, bool over) {
    return "{\"type\":\"card\",\"id\":" + std::to_string(id) + ",\"over\":" + (over ? "true" : "false") +
           ",\"server\":" + jsonString(server) + ",\"card\":" + jsonString(card) + "}";
}

// What the page's `submit` says: the card's number, a space, the answer. False: not that.
inline bool readSubmit(const std::string& body, uint32_t& id, std::string& answer) {
    const size_t at = body.find(' ');
    if (at == std::string::npos || at == 0 || at > 10) return false;
    uint64_t n = 0;
    for (size_t i = 0; i < at; ++i) {
        if (body[i] < '0' || body[i] > '9') return false;
        n = n * 10 + static_cast<uint64_t>(body[i] - '0');
    }
    if (!n || n > UINT32_MAX) return false;
    id = static_cast<uint32_t>(n);
    answer = body.substr(at + 1);
    return true;
}

class Card {
public:
    // The card's number, 0 while there is none.
    uint32_t id() const { return id_; }
    // The whole card (JSON), or null while pieces are missing.
    const std::string* json() const { return whole_ ? &*whole_ : nullptr; }
    // The answer went out and the server does not have all of it yet.
    bool answering() const {
        return std::any_of(out_.begin(), out_.end(), [](const std::string& p) { return !p.empty(); });
    }

    // A CARD from the server, after its type byte.
    void on(const uint8_t* p, size_t n, uint64_t session) {
        wire::Reader r{p, n};
        const uint64_t of = r.get<uint64_t>();
        const uint8_t what = r.get<uint8_t>();
        const uint32_t card = r.get<uint32_t>();
        if (!r.ok || of != session) return;
        if (what == OFFER) {
            const uint32_t size = r.get<uint32_t>();
            const uint16_t change = r.get<uint16_t>();
            if (!r.ok || (change_ && static_cast<int16_t>(change - *change_) < 0)) return;  // one that came late
            if (card == id_) return;
            *this = Card();
            change_ = change;
            if (!card || !size || size > kMaxCard) return;
            id_ = card;
            size_ = size;
            pieces_.resize((size_ + kPieceBytes - 1) / kPieceBytes);
        } else if (what == PIECE) {
            const size_t at = r.get<uint16_t>();
            if (!r.ok || !card || card != id_ || whole_ || at >= pieces_.size()) return;
            if (r.n != std::min(kPieceBytes, size_ - at * kPieceBytes)) return;
            pieces_[at].assign(reinterpret_cast<const char*>(r.p), r.n);
            if (firstMissing() < pieces_.size()) return;
            whole_.emplace();
            whole_->reserve(size_);
            for (const std::string& s : pieces_) *whole_ += s;
            pieces_.clear();
        } else if (what == GOT) {
            const uint16_t number = r.get<uint16_t>(), have = r.get<uint16_t>();
            if (!r.ok || !card || card != id_ || number != n_) return;
            for (size_t i = 0; i < out_.size(); ++i)
                if (have & (1u << i)) out_[i].clear();
        }
    }

    // The player pressed a button. False: there is no card, or the answer is too long.
    bool answer(const std::string& json) {
        if (!whole_ || json.empty() || json.size() > kMaxAnswer) return false;
        ++n_;
        out_.clear();
        for (size_t at = 0; at < json.size(); at += kPieceBytes) out_.push_back(json.substr(at, kPieceBytes));
        sentAt_.reset();
        return true;
    }

    // What to send now.
    std::vector<wire::Writer> due(uint64_t now, uint64_t session) {
        std::vector<wire::Writer> out;
        const size_t from = firstMissing();
        // The next lot as soon as this one is in; the same again when it stays away.
        if (from < pieces_.size() && (!askedAt_ || from >= askedTo_ || now - *askedAt_ >= kRetryMs)) {
            askedTo_ = std::min(pieces_.size(), from + kMaxGet);
            askedAt_ = now;
            wire::Writer w = message(session, GET);
            w.put<uint32_t>(id_);
            w.put<uint16_t>(static_cast<uint16_t>(from));
            w.put<uint8_t>(static_cast<uint8_t>(askedTo_ - from));
            out.push_back(std::move(w));
        }
        if (answering() && (!sentAt_ || now - *sentAt_ >= kRetryMs)) {
            sentAt_ = now;
            for (size_t i = 0; i < out_.size(); ++i) {
                if (out_[i].empty()) continue;
                wire::Writer w = message(session, ANSWER);
                w.put<uint32_t>(id_);
                w.put<uint16_t>(n_);
                w.put<uint8_t>(static_cast<uint8_t>(i));
                w.put<uint8_t>(static_cast<uint8_t>(out_.size()));
                w.b.insert(w.b.end(), out_[i].begin(), out_[i].end());
                out.push_back(std::move(w));
            }
        }
        return out;
    }

private:
    size_t firstMissing() const {
        return static_cast<size_t>(std::find_if(pieces_.begin(), pieces_.end(), [](const std::string& p) { return p.empty(); }) -
                                   pieces_.begin());
    }

    std::optional<uint16_t> change_;  // the newest OFFER's change number
    uint32_t id_ = 0;
    size_t size_ = 0;
    std::vector<std::string> pieces_;  // empty: not here yet
    std::optional<uint64_t> askedAt_;
    size_t askedTo_ = 0;
    std::optional<std::string> whole_;
    uint16_t n_ = 0;                // our answers to this card
    std::vector<std::string> out_;  // the last one's pieces; empty: the server has it
    std::optional<uint64_t> sentAt_;
};

}  // namespace joincard
