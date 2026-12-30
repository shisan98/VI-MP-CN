// launcherline.h: one message between vimp.dll and `vimp ingame` (launcherpage.h) as a line of text. The same in Rust:
// cli/src/ingame.rs (`line`, `parse`). `VIMP1`, the command and its fields, with tabs between them; what is not such a
// line is something the program printed, and no message.
#pragma once
#include <string>
#include <vector>

namespace launcherline {

inline constexpr char kMark[] = "VIMP1\t";

// With its end.
inline std::string make(const std::vector<std::string>& words) {
    std::string out = "VIMP1";
    for (const std::string& w : words) {
        out += '\t';
        for (char c : w) {
            if (c == '\\') out += "\\\\";
            else if (c == '\t') out += "\\t";
            else if (c == '\n') out += "\\n";
            else if (c == '\r') out += "\\r";
            else out += c;
        }
    }
    return out + '\n';
}

// The command and its fields; empty for a line that is no message.
inline std::vector<std::string> parse(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r')) text.pop_back();
    if (text.rfind(kMark, 0) != 0) return {};
    std::vector<std::string> words(1);
    for (size_t i = sizeof kMark - 1; i < text.size(); ++i) {
        if (text[i] == '\t') {
            words.emplace_back();
        } else if (text[i] == '\\' && i + 1 < text.size()) {
            const char c = text[++i];
            words.back() += c == 't' ? '\t' : c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        } else {
            words.back() += text[i];
        }
    }
    return words;
}

}  // namespace launcherline
