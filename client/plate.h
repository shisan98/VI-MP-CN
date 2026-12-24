// The text shared by scripts and the vehicle plate node. See proto::Plate.
#pragma once
#include <string>

namespace plate {
// Inside the client an empty text means "none": a read, or nothing known yet. A blank plate is this one space.
// Scripts and the wire say it with an empty text; a space of their own is refused.
inline const std::string kBlank = " ";

inline bool normalize(std::string& value) {
    if (value.empty() || value.size() > 8 || value.front() == ' ' || value.back() == ' ') return false;
    for (char& c : value) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 'a' + 'A');
        if (c != ' ' && !(c >= 'A' && c <= 'Z') && !(c >= '0' && c <= '9')) return false;
    }
    return true;
}
// A text from a script or the wire.
inline bool parse(std::string& value) {
    if (!value.empty()) return normalize(value);
    value = kBlank;
    return true;
}
// The same text for a script or the wire.
inline std::string plain(const std::string& value) { return value == kBlank ? std::string{} : value; }
}  // namespace plate
