// conbind.h: the F8 console's `bind`, `unbind` and `exec` without Windows and the game: the words of a line with
// quotes, the commands of a line, the names of the keys, the list of binds and its file.
//
// The key names are FiveM's (docs.fivem.net, input mapper parameter ids: KEYBOARD and MOUSE_BUTTON); the client
// scripts' RegisterKeyMapping reads them here too. conbind_test.cpp checks this part; console.h runs it.
#pragma once
#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "keyheld.h"

namespace conbind {

inline std::string upper(std::string s) {
    for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    return s;
}

// The words of a line; "two words" is one, and \" in it a quote.
inline std::vector<std::string> args(const std::string& line) {
    std::vector<std::string> out;
    std::string w;
    bool quoted = false, any = false;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (quoted && c == '\\' && i + 1 < line.size() && (line[i + 1] == '"' || line[i + 1] == '\\')) {
            w += line[++i];
        } else if (c == '"') {
            quoted = !quoted;
            any = true;
        } else if (!quoted && (c == ' ' || c == '\t')) {
            if (any || !w.empty()) out.push_back(w);
            w.clear();
            any = false;
        } else {
            w += c;
        }
    }
    if (any || !w.empty()) out.push_back(w);
    return out;
}

// A word as `args` reads it back.
inline std::string quoted(const std::string& s) {
    std::string out = "\"";
    for (char c : s) {
        if (c == '"' || c == '\\') out += '\\';
        out += c;
    }
    return out + "\"";
}

// The commands of a line: `say hi; me waves` is two. A ; in quotes is text.
inline std::vector<std::string> commands(const std::string& line) {
    std::vector<std::string> out;
    std::string c;
    bool inQuotes = false;
    auto end = [&] {
        const size_t a = c.find_first_not_of(" \t"), b = c.find_last_not_of(" \t");
        if (a != std::string::npos) out.push_back(c.substr(a, b - a + 1));
        c.clear();
    };
    for (size_t i = 0; i < line.size(); ++i) {
        if (inQuotes && line[i] == '\\' && i + 1 < line.size()) {
            c += line[i];
            c += line[++i];
            continue;
        }
        if (line[i] == '"') inQuotes = !inQuotes;
        if (line[i] == ';' && !inQuotes) end();
        else c += line[i];
    }
    end();
    return out;
}

// The commands of a file, in order: `#` and `//` lines are comments.
inline std::vector<std::string> script(std::string text) {
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
    std::vector<std::string> out;
    size_t at = 0;
    while (at < text.size()) {
        size_t nl = text.find('\n', at);
        if (nl == std::string::npos) nl = text.size();
        std::string l = text.substr(at, nl - at);
        at = nl + 1;
        while (!l.empty() && (l.back() == '\r' || l.back() == ' ')) l.pop_back();
        const size_t a = l.find_first_not_of(" \t");
        if (a == std::string::npos || l[a] == '#' || l.compare(a, 2, "//") == 0) continue;
        for (std::string& c : commands(l)) out.push_back(std::move(c));
    }
    return out;
}

// What `exec` may open: a .cfg by its name alone, so it stays in its folder.
inline bool fileName(const std::string& s) {
    if (s.size() < 5 || s.size() > 64 || s[0] == '.' || upper(s.substr(s.size() - 4)) != ".CFG") return false;
    return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c < 0x80 && (std::isalnum(c) || c == '.' || c == '-' || c == '_'); });
}

// The address `connect` takes, with its port; empty when it is none. A vimp:// link works too. Only what an address
// has, and never a leading '-': it becomes an argument of vimp.exe.
inline std::string address(std::string s) {
    for (const char* p : {"vimp://", "connect/", "join/"}) {
        const std::string start = p;
        if (upper(s.substr(0, start.size())) == upper(start)) s.erase(0, start.size());
    }
    while (!s.empty() && s.back() == '/') s.pop_back();
    const size_t colon = s.find(':');
    const std::string host = s.substr(0, colon);
    if (host.empty() || host.size() > 253 || !std::isalnum(static_cast<unsigned char>(host[0]))) return {};
    if (!std::all_of(host.begin(), host.end(), [](unsigned char c) { return c < 0x80 && (std::isalnum(c) || c == '.' || c == '-'); })) return {};
    if (colon == std::string::npos) return host + ":7788";
    const std::string port = s.substr(colon + 1);
    if (port.empty() || port.size() > 5 || port.find_first_not_of("0123456789") != std::string::npos) return {};
    const int n = std::stoi(port);
    return n > 0 && n < 65536 ? host + ":" + port : std::string();
}

// A KEYBOARD name's Windows virtual key; 0: not one.
inline int keyboardKey(std::string k) {
    k = upper(std::move(k));
    if (k.size() == 1 && ((k[0] >= 'A' && k[0] <= 'Z') || (k[0] >= '0' && k[0] <= '9'))) return k[0];
    if ((k.size() == 2 || k.size() == 3) && k[0] == 'F' && k.find_first_not_of("0123456789", 1) == std::string::npos) {
        const int n = std::stoi(k.substr(1));
        if (n >= 1 && n <= 24) return 0x70 + n - 1;
    }
    if (k.size() == 7 && k.rfind("NUMPAD", 0) == 0 && k[6] >= '0' && k[6] <= '9') return 0x60 + (k[6] - '0');
    static const std::map<std::string, int> names = {
        {"BACK", 0x08}, {"TAB", 0x09}, {"RETURN", 0x0D}, {"PAUSE", 0x13}, {"CAPITAL", 0x14}, {"CAPSLOCK", 0x14},
        {"ESCAPE", 0x1B}, {"SPACE", 0x20}, {"PAGEUP", 0x21}, {"PRIOR", 0x21}, {"PAGEDOWN", 0x22}, {"NEXT", 0x22},
        {"END", 0x23}, {"HOME", 0x24}, {"LEFT", 0x25}, {"UP", 0x26}, {"RIGHT", 0x27}, {"DOWN", 0x28},
        {"SNAPSHOT", 0x2C}, {"SYSRQ", 0x2C}, {"INSERT", 0x2D}, {"DELETE", 0x2E}, {"LWIN", 0x5B}, {"RWIN", 0x5C},
        {"APPS", 0x5D}, {"MULTIPLY", 0x6A}, {"ADD", 0x6B}, {"SUBTRACT", 0x6D}, {"DECIMAL", 0x6E}, {"DIVIDE", 0x6F},
        {"NUMLOCK", 0x90}, {"SCROLL", 0x91}, {"LSHIFT", 0xA0}, {"RSHIFT", 0xA1}, {"LCONTROL", 0xA2}, {"LCTRL", 0xA2},
        {"RCONTROL", 0xA3}, {"RCTRL", 0xA3}, {"LMENU", 0xA4}, {"LALT", 0xA4}, {"RMENU", 0xA5}, {"RALT", 0xA5},
        {"SEMICOLON", 0xBA}, {"OEM_1", 0xBA}, {"EQUALS", 0xBB}, {"PLUS", 0xBB}, {"COMMA", 0xBC}, {"MINUS", 0xBD},
        {"PERIOD", 0xBE}, {"SLASH", 0xBF}, {"OEM_2", 0xBF}, {"GRAVE", 0xC0}, {"OEM_3", 0xC0}, {"LBRACKET", 0xDB},
        {"OEM_4", 0xDB}, {"BACKSLASH", 0xDC}, {"OEM_5", 0xDC}, {"RBRACKET", 0xDD}, {"OEM_6", 0xDD},
        {"APOSTROPHE", 0xDE}, {"OEM_7", 0xDE}, {"OEM_102", 0xE2}};
    const auto f = names.find(k);
    return f == names.end() ? 0 : f->second;
}

// A MOUSE_BUTTON name's virtual key; 0: not one Windows gives us (the wheel, extra buttons past the second).
inline int mouseKey(const std::string& k) {
    static const std::map<std::string, int> names = {
        {"MOUSE_LEFT", 0x01}, {"MOUSE_RIGHT", 0x02}, {"MOUSE_MIDDLE", 0x04}, {"MOUSE_EXTRABTN1", 0x05}, {"MOUSE_EXTRABTN2", 0x06}};
    const auto f = names.find(upper(k));
    return f == names.end() ? 0 : f->second;
}

struct Bind {
    std::string mapper, key, command;
    int vk = 0;
    bool down = false, stale = true;  // stale: held since before it counted, so it waits to be let go
};

class Binds {
public:
    static constexpr size_t kMax = 256;

    const std::vector<Bind>& list() const { return binds_; }

    // Why it was not added, or "". The same command twice on a key is kept once; two commands both run, as FiveM's.
    std::string add(const std::string& mapper, const std::string& key, const std::string& command) {
        Bind b;
        if (const std::string why = read(mapper, key, b); !why.empty()) return why;
        if (commands(command).empty()) return "which command? bind " + b.mapper + " " + b.key + " \"me waves\"";
        for (const Bind& o : binds_)
            if (o.vk == b.vk && o.command == command) return "";
        if (binds_.size() >= kMax) return "that is " + std::to_string(kMax) + " binds already: unbind one first";
        b.command = command;
        binds_.push_back(std::move(b));
        return "";
    }
    // Why nothing was taken away, or "".
    std::string remove(const std::string& mapper, const std::string& key) {
        Bind b;
        if (const std::string why = read(mapper, key, b); !why.empty()) return why;
        const size_t before = binds_.size();
        binds_.erase(std::remove_if(binds_.begin(), binds_.end(), [&](const Bind& o) { return o.vk == b.vk; }), binds_.end());
        return before == binds_.size() ? b.mapper + " " + b.key + " has no bind" : "";
    }

    static std::string say(const Bind& b) { return "bind " + b.mapper + " " + quoted(b.key) + " " + quoted(b.command); }
    std::string file() const {
        std::string out = "# VI:MP: the keys bound with bind in the F8 console.\n";
        for (const Bind& b : binds_) out += say(b) + "\n";
        return out;
    }
    // Reads what file() wrote. Only bind lines count; one that is not understood is left out and told in `bad`.
    void load(const std::string& text, std::vector<std::string>& bad) {
        binds_.clear();
        for (const std::string& l : script(text)) {
            const std::vector<std::string> w = args(l);
            if (w.size() != 4 || upper(w[0]) != "BIND" || !add(w[1], w[2], w[3]).empty()) bad.push_back(l);
        }
    }

    // One pass: what the keys pressed and let go now run. `+name` runs on the press and `-name` when let go, also when
    // the keys stop counting (the chat opens, another window comes to the front).
    template <class Held> std::vector<std::string> step(bool counts, Held held) {
        std::vector<std::string> out;
        for (Bind& b : binds_) {
            const bool down = keyheld::down(held(b.vk), counts, b.stale);
            if (down == b.down) continue;
            b.down = down;
            for (const std::string& c : commands(b.command)) {
                if (down) out.push_back(c);
                else if (c[0] == '+') out.push_back("-" + c.substr(1));
            }
        }
        return out;
    }

private:
    static std::string read(const std::string& mapper, const std::string& key, Bind& b) {
        b.mapper = upper(mapper);
        b.key = upper(key);
        if (b.mapper != "KEYBOARD" && b.mapper != "MOUSE_BUTTON") return mapper + ": keyboard or mouse_button";
        b.vk = b.mapper == "KEYBOARD" ? keyboardKey(b.key) : mouseKey(b.key);
        if (!b.vk) return b.mapper + " has no key " + key + " (as FiveM names them: F3, ADD, NUMPAD1, MOUSE_EXTRABTN1...)";
        return "";
    }
    std::vector<Bind> binds_;
};

}  // namespace conbind
