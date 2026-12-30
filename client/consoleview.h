#pragma once
#include "chatedit.h"
#include "concore.h"
#include "contoolbar.h"
#include "ui_kit.h"

#include <map>

namespace consoleview {

// The colours of FiveM's console; warnings, errors and the picked line's keep VI:MP's.
constexpr uint32_t kBack = 0x1F2731, kBar = 0x222324, kEdge = 0x3D7FA3, kField = 0x15191F, kLit = 0x2F5F7C, kInk = 0xE6E6E6, kDim = 0x9AA4AE;
constexpr float kBackA = 0.80f;

struct Panel {
    concore::View* view = nullptr;
    const chatedit::Line* entry = nullptr;
    bool finding = false;
    std::vector<std::string> fit;
    std::string flash;
    uint64_t lastEdit = 0;
};

inline float advance(uint32_t c) {
    static std::map<uint32_t, float> wide;
    static float plain[128];
    static float size = 0;
    const float px = std::round(kit::u(16));
    if (size != px) {
        size = px;
        wide.clear();
        for (float& w : plain) w = 0;
    }
    float& w = c < 128 ? plain[c] : wide[c];
    if (w <= 0) {
        std::string s;
        if (c < 0x80) s += static_cast<char>(c);
        else if (c < 0x800) s += {static_cast<char>(0xC0 | (c >> 6)), static_cast<char>(0x80 | (c & 0x3F))};
        else if (c < 0x10000) s += {static_cast<char>(0xE0 | (c >> 12)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
        else s += {static_cast<char>(0xF0 | (c >> 18)), static_cast<char>(0x80 | ((c >> 12) & 0x3F)), static_cast<char>(0x80 | ((c >> 6) & 0x3F)), static_cast<char>(0x80 | (c & 0x3F))};
        std::string ten;
        for (int i = 0; i < 10; ++i) ten += s;
        w = std::max(0.1f, kit::monoMeasure(ten, px) / 10.0f);
    }
    return w;
}

inline float widthOf(const std::string& s, size_t from, size_t to) {
    float w = 0;
    for (size_t i = from; i < to && i < s.size();) {
        uint32_t c = 0;
        i += concore::charAt(s, i, c);
        w += advance(c);
    }
    return w;
}

struct Place {
    float x, y, w, h, menuH, top, barY, barH, rowH, textX;
    size_t rows;
};

inline Place place() {
    using namespace kit;
    Place p{};
    p.x = 0, p.y = 0, p.w = static_cast<float>(W), p.h = std::round(H * 0.44f);
    p.rowH = u(20), p.menuH = u(26), p.barH = u(28);
    p.top = p.y + p.menuH + u(8);
    p.barY = p.y + p.h - p.barH;
    p.rows = static_cast<size_t>(std::max(1, static_cast<int>((p.barY - p.top - u(6)) / p.rowH)));
    p.textX = p.x + u(16);
    return p;
}

// The menu bar's place, for the pointer and for drawing.
inline contoolbar::Layout menus(const Place& p) {
    return {p.x + kit::u(4), p.y, p.w - kit::u(8), p.menuH, kit::monoMeasure("0", std::round(kit::u(16)))};
}

inline void layout(concore::View& v, const Place& p) {
    const float room = std::max(kit::u(80), p.x + p.w - kit::u(12) - p.textX);
    v.layout(room, room - kit::u(14), kit::u(18), advance);
}

inline uint32_t colourOf(const concore::Line& l, bool more) {
    if (l.level == concore::TYPED || l.level == concore::REPLY) return kInk;
    if (more) return kDim;
    return l.level == concore::ERR ? kit::kDanger : l.level == concore::WARN ? kit::kWarn : kInk;
}

// ^0 to ^9, as FiveM's.
inline uint32_t codeColour(char code) {
    static constexpr uint32_t k[10] = {0xFFFFFF, 0xFF4444, 0x99CC00, 0xFFBB33, 0x2F9BE0, 0x55C8F0, 0xB98AE0, kInk, 0xE03A3A, 0xE8489A};
    return k[code - '0'];
}

inline uint32_t valueColour(const concore::Line& l, const concore::Node& n) {
    const char c = n.at < l.text.size() ? l.text[n.at] : 0;
    return n.kind ? kDim : c == '"' || c == '\'' || c == '`' ? kit::kOk : kit::kAqua;
}

inline void arrow(float x, float y, float h, bool open) {
    using namespace kit;
    const float d = u(4), cy = std::round(y + h / 2);
    for (float i = 0; i < d; i += 1) {
        if (open) rect(x - d + i, cy - d / 2 + i, 2 * (d - i), 1, kSand, 1);
        else rect(x - d / 2 + i, cy - d + i, 1, 2 * (d - i), kSand, 1);
    }
}

inline void draw(Panel& v, uint64_t now) {
    using namespace kit;
    const Place p = place();
    const float x = p.x, y = p.y, w = p.w, rowH = p.rowH, barH = p.barH, barY = p.barY;
    const float px = std::round(u(16)), smallPx = std::round(u(14));
    rect(x, y + p.menuH, w, p.h - p.menuH, kBack, kBackA);
    rect(x, y, w, p.menuH, kBar, 0.97f);
    rect(x, y, w, std::max(1.0f, u(1)), kEdge);
    rect(x, y + p.menuH - std::max(1.0f, u(1)), w, std::max(1.0f, u(1)), kEdge);
    // The right of the menu bar: what is filtered, and what the keys do with a line picked.
    std::string note;
    const concore::Filter& f = v.view->filter();
    if (f.on()) {
        note = f.level == concore::ERR ? "errors" : f.level == concore::WARN ? "warnings and errors" : "";
        if (!v.view->wanted().empty()) note += (note.empty() ? "\"" : " \"") + f.text + "\"";
        note += ": " + std::to_string(v.view->found()) + (v.view->found() == 1 ? " line" : " lines");
    }
    const concore::View::Fold fold = v.view->pickedFold();
    const char* keys = v.finding                          ? "Enter keeps the filter, Esc shows every line"
                       : fold == concore::View::CLOSED ? "Enter opens it, Ctrl+C copies"
                       : fold == concore::View::OPEN   ? "Enter closes it, Ctrl+C copies"
                       : v.view->picked()              ? "Ctrl+C copies the line"
                                                       : "";
    if (!v.flash.empty()) note = v.flash;
    else if (*keys) note += (note.empty() ? "" : "   ") + std::string(keys);
    if (!note.empty()) mono(note, x + w - u(12) - monoMeasure(note, smallPx), y + (p.menuH - smallPx * 1.17f) / 2, smallPx, v.flash.empty() ? kDim : kInk);

    // The lines, newest at the bottom.
    const std::vector<concore::View::Shown> rows = v.view->shown(p.rows);
    float ly = barY - u(6) - rowH * static_cast<float>(rows.size());
    for (const auto& s : rows) {
        const concore::Line& l = s.entry->line;
        const concore::TextRow& r = s.entry->rows[s.row];
        const float tx = p.textX + (r.node >= 0 ? u(18) * static_cast<float>(r.depth + 1) : s.row ? u(14) : 0.0f);
        const bool picked = v.view->picked(s);
        if (picked) rect(x, ly, w, rowH, kLit, 0.55f);
        for (const std::string& word : v.view->wanted()) {
            const std::string low = concore::lower(r.text);
            for (size_t at = low.find(word); at != std::string::npos; at = low.find(word, at + word.size()))
                rect(tx + widthOf(r.text, 0, at), ly + u(1), widthOf(r.text, at, at + word.size()), rowH - u(2), kSun, 0.28f);
        }
        const concore::Node* node = r.node < 0 ? nullptr : &s.entry->tree[static_cast<size_t>(r.node)];
        const concore::View::Fold own = node ? concore::View::foldOf(*node) : concore::View::foldOf(*s.entry);
        if (own != concore::View::FLAT && (node ? r.label > 0 || node->depth == 0 : !s.row)) arrow(tx - u(9), ly, rowH, own == concore::View::OPEN);
        if (node) {
            const std::string label = r.text.substr(0, r.label);
            mono(label, tx, ly, px, kInk);
            mono(r.text.substr(r.label), tx + widthOf(r.text, 0, r.label), ly, px, valueColour(l, *node));
        } else {
            for (size_t i = 0, next = 0; i < r.text.size(); i = next) {
                const char code = concore::View::colourAt(s, i, next);
                mono(r.text.substr(i, next - i), tx + widthOf(r.text, 0, i), ly, px, code ? codeColour(code) : colourOf(l, r.more));
            }
        }
        if (picked && !s.row) {  // the time of the line picked: FiveM's console has no column of them
            const float sw = monoMeasure(s.entry->stamp, smallPx) + u(16);
            rect(x + w - sw, ly, sw, rowH, kBar);
            mono(s.entry->stamp, x + w - sw + u(8), ly + u(2), smallPx, kInk);
        }
        ly += rowH;
    }
    if (v.view->scrolled() > 0) {
        const std::string below = std::to_string(v.view->scrolled()) + (v.view->scrolled() == 1 ? " row below (PgDn)" : " rows below (PgDn)");
        const float bw = monoMeasure(below, smallPx) + u(16);
        rect(x + w - bw - u(12), barY - u(24), bw, u(20), kBar, 0.95f);
        mono(below, x + w - bw - u(4), barY - u(22), smallPx, kInk);
    }

    // The entry line.
    rect(x, barY, w, barH, kField, 0.95f);
    rect(x, barY, w, std::max(1.0f, u(1)), kEdge);
    const float tx = p.textX, ty = barY + (barH - px * 1.17f) / 2;
    float ex = tx + mono(v.finding ? "filter " : "> ", tx, ty, px, v.finding ? kDim : kInk);
    const std::string& e = v.entry->text;
    float room = x + w - u(12) - ex;
    // The names that fit the first word, on the right.
    if (!v.finding && !v.fit.empty()) {
        std::string hint;
        for (size_t i = 0; i < v.fit.size() && i < 8; ++i) hint += (i ? "  " : "") + v.fit[i];
        if (v.fit.size() > 8) hint += "  +" + std::to_string(v.fit.size() - 8);
        const float hw = monoMeasure(hint, smallPx);
        mono(hint, x + w - u(12) - hw, barY + (barH - smallPx * 1.17f) / 2, smallPx, kDim);
        room -= hw + u(16);
    }
    // The text, its end in view when it is longer than the bar.
    const chatedit::Line& line = *v.entry;
    size_t from = 0;
    while (from < line.cur && monoMeasure(e.substr(from, line.cur - from), px) > room) from = chatedit::nextChar(e, from);
    auto at = [&](size_t i) { i = std::max(i, from); return ex + monoMeasure(e.substr(from, i - from), px); };
    if (line.hasSel()) {
        const float a0 = at(line.selLo()), a1 = at(line.selHi());
        rect(a0, barY + u(5), a1 - a0, barH - u(9), kLit, 0.9f);
    }
    std::string shown = e.substr(from);
    while (!shown.empty() && monoMeasure(shown, px) > room) shown.resize(chatedit::prevChar(shown, shown.size()));
    mono(shown, ex, ty, px, kInk);
    if (now - v.lastEdit < 600 || (now / 530) % 2 == 0) rect(std::round(at(line.cur)), barY + u(6), std::max(1.0f, u(1)), barH - u(11), kInk);
}

// The names on the menu bar and the open menu, over draw()'s panel. `hot`: what the pointer is on (State::hit).
// `checked` says whether an option's command is on now.
template <class Checked>
inline void drawMenus(const contoolbar::State& s, const contoolbar::Layout& l, int hot, Checked checked) {
    using namespace kit;
    const float px = std::max(6.0f, std::floor(l.cell / 0.5498f + 0.05f)), ty = (l.row - px * 1.17f) / 2;
    for (int i = 0; i < contoolbar::menuCount; ++i) {
        const contoolbar::Bounds b = l.header(i);
        if (i == s.menu || i == hot) rect(b.x, b.y, b.w, b.h, kLit, i == s.menu ? 1.0f : 0.6f);
        mono(contoolbar::menus[i].label, b.x + l.cell, b.y + ty, px, kInk);
    }
    if (!s.count()) return;
    const contoolbar::Bounds first = l.entry(s.menu, 0);
    const float line = std::max(1.0f, u(1)), tall = l.row * static_cast<float>(s.count());
    rect(first.x - line, first.y, first.w + 2 * line, tall + line, kEdge);
    rect(first.x, first.y, first.w, tall, kBar);
    for (int i = 0; i < s.count(); ++i) {
        const contoolbar::Bounds b = l.entry(s.menu, i);
        const contoolbar::Item& item = s.item(i);
        if (i == s.row) rect(b.x, b.y, b.w, b.h, kLit);
        if (item.check) {
            const float d = std::round(l.row * 0.5f), bx = std::round(b.x + l.cell), by = std::round(b.y + (l.row - d) / 2);
            const bool on = checked(std::string(item.command));
            rect(bx, by, d, d, kDim);
            rect(bx + line, by + line, d - 2 * line, d - 2 * line, kField);
            if (on) rect(bx + 3 * line, by + 3 * line, d - 6 * line, d - 6 * line, 0x55C8F0);
        }
        mono(item.label, b.x + 4 * l.cell, b.y + ty, px, kInk);
        if (item.command) {  // what to type for the same
            std::string c = item.command;
            while (!c.empty() && c.back() == ' ') c.pop_back();
            mono(c, b.x + b.w - l.cell - monoMeasure(c, px), b.y + ty, px, kDim);
        }
    }
}

}
