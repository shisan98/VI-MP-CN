// The microphone, the webcam and the player's own network for resource pages: what the player answered, per server and resource. No window, no
// game in it (nui_media_test.cpp).
//
// `vimp nui` (cli/src/nui_media.rs) hands every getUserMedia of a resource's page over, and every request to the
// player's PC or a device of their network. An answer given before settles
// it at once; otherwise it waits up to a minute for the player, who answers in the F2 menu (settings.h). No answer is a
// "no" for now, nothing is kept, and the same page asks nobody again for another minute. Allowed and blocked are kept in
// a file, one line each: server, resource, `mic`, `cam` or `net`, `allow` or `block`, with tabs between.
//
// The menu's keys come on the host's input thread, the rest on the script thread: everything takes the lock.
#pragma once

#include <algorithm>
#include <cstdint>
#include <mutex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace nui_media {

enum class Kind { Mic, Cam, Net };
// In the menu's order: left is less, right is more.
enum class Answer { Block, Ask, Allow };

constexpr uint64_t kWaitMs = 60000, kQuietMs = 60000;
constexpr size_t kMostKept = 2000, kMostWaiting = 32, kMostRows = 128;

inline const char* word(Kind k) { return k == Kind::Mic ? "mic" : k == Kind::Cam ? "cam" : "net"; }
inline const char* device(Kind k) { return k == Kind::Mic ? "microphone" : k == Kind::Cam ? "webcam" : "local network"; }
// The word's kind; false for a word that is none.
inline bool parse(const std::string& s, Kind& k) {
    for (Kind one : {Kind::Mic, Kind::Cam, Kind::Net})
        if (s == word(one)) {
            k = one;
            return true;
        }
    return false;
}

// Whether `address` (host:port, as serverkeys::normalize gives it) is on the player's own PC or network. The pages of
// such a server are the player's or a neighbour's, and fetch from it: they are not asked about.
inline bool onOwnNetwork(const std::string& address) {
    std::string host = address.substr(0, address.rfind(':'));
    if (!host.empty() && host.front() == '[') host = host.substr(1, host.find(']') - 1);
    if (host == "localhost" || host == "::1") return true;
    if (host.find(':') != std::string::npos) {
        const std::string head = host.substr(0, host.find(':'));
        return head.size() == 4 && (!head.compare(0, 2, "fc") || !head.compare(0, 2, "fd") || !head.compare(0, 3, "fe8"));
    }
    unsigned part[4] = {}, n = 0, digits = 0;
    for (char c : host) {
        if (c == '.') {
            if (!digits || ++n > 3) return false;
            digits = 0;
        } else if (c >= '0' && c <= '9' && ++digits <= 3) {
            part[n] = part[n] * 10 + static_cast<unsigned>(c - '0');
        } else {
            return false;
        }
    }
    if (n != 3 || !digits) return false;
    return part[0] == 127 || part[0] == 10 || (part[0] == 172 && part[1] >= 16 && part[1] < 32) || (part[0] == 192 && part[1] == 168) ||
           (part[0] == 169 && part[1] == 254) || (part[0] == 100 && part[1] >= 64 && part[1] < 128);
}

struct Row {
    std::string resource;
    Kind kind;
    Answer answer;
    bool waiting, live;
    uint64_t id;
};

// What the player is being asked now: one resource, and the devices it wants.
struct Asking {
    std::string resource;
    bool mic = false, cam = false, net = false;
    float left = 0;   // of the time to answer, 1 to 0
    uint64_t id = 0;  // its first row (0: nobody asks)
};

class Permissions {
public:
    void load(const std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        entries_.clear();
        std::istringstream in(text);
        std::string line;
        while (std::getline(in, line) && entries_.size() < kMostKept) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            std::istringstream fields(line);
            std::string server, resource, kind, answer;
            Kind k;
            if (!std::getline(fields, server, '\t') || !std::getline(fields, resource, '\t') || !std::getline(fields, kind, '\t') ||
                !std::getline(fields, answer) || server.empty() || resource.empty() || !parse(kind, k) ||
                (answer != "allow" && answer != "block"))
                continue;
            entry(server, resource, k).answer = answer == "allow" ? Answer::Allow : Answer::Block;
        }
    }

    // The file's text, when an answer changed since the last call.
    bool changed(std::string& text) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (!std::exchange(dirty_, false)) return false;
        text.clear();
        for (const Entry& e : entries_)
            if (e.answer != Answer::Ask)
                text += e.server + '\t' + e.resource + '\t' + word(e.kind) + '\t' + (e.answer == Answer::Allow ? "allow" : "block") + '\n';
        return true;
    }

    // The server played on, as serverkeys::normalize gives it.
    void server(const std::string& address) {
        std::lock_guard<std::mutex> lock(mutex_);
        server_ = address;
    }

    // Whether that server is on the player's own PC or network.
    bool ownNetwork() {
        std::lock_guard<std::mutex> lock(mutex_);
        return onOwnNetwork(server_);
    }

    // A page asks: `request` is the helper's number for it, answered through takeReplies.
    void ask(uint32_t request, const std::string& resource, Kind kind, uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        if (server_.empty() || (!find(resource, kind) && entries_.size() >= kMostKept)) return reply(request, false);
        Entry& e = entry(server_, resource, kind);
        if (e.answer != Answer::Ask) return reply(request, e.answer == Answer::Allow);
        if (now < e.quietUntil || e.waiting.size() >= kMostWaiting) return reply(request, false);
        if (e.waiting.empty()) e.since = now;
        e.waiting.push_back(request);
    }

    // Asks nobody answered in time.
    void tick(uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Entry& e : entries_) {
            if (e.waiting.empty() || now - e.since < kWaitMs) continue;
            settle(e, false);
            e.quietUntil = now + kQuietMs;
        }
    }

    // The page went away: its asks go with it, and nothing of it is in use.
    void drop(const std::string& resource) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Entry& e : entries_)
            if (e.server == server_ && e.resource == resource) quiet(e);
    }

    // The page window went away.
    void clear() {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Entry& e : entries_) quiet(e);
        replies_.clear();
        revoked_.clear();
    }

    void live(const std::string& resource, bool mic, bool cam) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Kind k : {Kind::Mic, Kind::Cam})
            if (Entry* e = find(resource, k)) e->live = k == Kind::Mic ? mic : cam;
    }

    // The menu's rows on this server: what was answered before, and what was asked in this session.
    std::vector<Row> rows() {
        std::lock_guard<std::mutex> lock(mutex_);
        std::vector<Row> out;
        for (const Entry& e : entries_)
            if (e.server == server_ && out.size() < kMostRows)
                out.push_back({e.resource, e.kind, e.answer, !e.waiting.empty(), e.live, e.id});
        return out;
    }

    // A row stepped. While its page waits, right allows and left blocks.
    bool step(uint64_t id, int dir) {
        std::lock_guard<std::mutex> lock(mutex_);
        for (Entry& e : entries_) {
            if (e.id != id) continue;
            const Answer was = e.answer;
            if (!e.waiting.empty()) e.answer = dir > 0 ? Answer::Allow : Answer::Block;
            else e.answer = static_cast<Answer>(std::clamp(static_cast<int>(was) + (dir > 0 ? 1 : -1), 0, 2));
            if (e.answer == was) return false;
            dirty_ = true;
            e.quietUntil = 0;
            if (was == Answer::Allow) revoked_.push_back({e.resource, e.kind});
            if (e.answer != Answer::Ask) settle(e, e.answer == Answer::Allow);
            return true;
        }
        return false;
    }

    Asking asking(uint64_t now) {
        std::lock_guard<std::mutex> lock(mutex_);
        const Entry* first = nullptr;
        for (const Entry& e : entries_)
            if (!e.waiting.empty() && (!first || e.since < first->since)) first = &e;
        Asking a;
        if (!first) return a;
        a.resource = first->resource;
        a.id = first->id;
        a.left = now <= first->since ? 1.0f : std::max(0.0f, 1.0f - static_cast<float>(now - first->since) / kWaitMs);
        for (const Entry& e : entries_)
            if (!e.waiting.empty() && e.server == first->server && e.resource == first->resource) (e.kind == Kind::Mic ? a.mic : e.kind == Kind::Cam ? a.cam : a.net) = true;
        return a;
    }

    std::vector<std::pair<uint32_t, bool>> takeReplies() {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::exchange(replies_, {});
    }

    // Permissions taken back since the last call.
    std::vector<std::pair<std::string, Kind>> takeRevoked() {
        std::lock_guard<std::mutex> lock(mutex_);
        return std::exchange(revoked_, {});
    }

private:
    struct Entry {
        std::string server, resource;
        Kind kind;
        uint64_t id;
        Answer answer = Answer::Ask;
        std::vector<uint32_t> waiting;
        uint64_t since = 0, quietUntil = 0;
        bool live = false;
    };

    Entry* find(const std::string& resource, Kind kind) {
        for (Entry& e : entries_)
            if (e.server == server_ && e.resource == resource && e.kind == kind) return &e;
        return nullptr;
    }

    Entry& entry(const std::string& server, const std::string& resource, Kind kind) {
        for (Entry& e : entries_)
            if (e.server == server && e.resource == resource && e.kind == kind) return e;
        entries_.push_back({server, resource, kind, ++nextId_, Answer::Ask, {}, 0, 0, false});
        return entries_.back();
    }

    void reply(uint32_t request, bool allow) { replies_.push_back({request, allow}); }

    void settle(Entry& e, bool allow) {
        for (uint32_t request : e.waiting) reply(request, allow);
        e.waiting.clear();
    }

    static void quiet(Entry& e) {
        e.waiting.clear();
        e.live = false;
    }

    std::mutex mutex_;
    std::string server_;
    std::vector<Entry> entries_;
    std::vector<std::pair<uint32_t, bool>> replies_;
    std::vector<std::pair<std::string, Kind>> revoked_;
    uint64_t nextId_ = 0;
    bool dirty_ = false;
};

}  // namespace nui_media
