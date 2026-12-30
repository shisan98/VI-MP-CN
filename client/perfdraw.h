// perfdraw.h: how the performance strip and the graph panels look (kit: ui_kit.h). perf.h gives them their numbers;
// ui_preview draws them without the game (scenes 21 and 22).
#pragma once
#include "perfstats.h"
#include "ui_kit.h"

namespace kit {

struct PerfCell {
    std::string label, value;
    uint32_t colour = kSand;
};

// FiveM's cl_drawPerf: one line in the top left corner, a cell each. Returns its height.
inline float perfStrip(const std::vector<PerfCell>& cells) {
    const float h = u(28), px = std::round(u(16)), lab = u(12);
    float w = 0;
    std::vector<float> ws;
    for (const PerfCell& c : cells) {
        // Wide enough for three digits, so the cells do not shift with every number.
        const float cw = measure(c.label, lab, XBOLD, 100) + u(7) + std::max(plainMeasure(c.value, px), plainMeasure("000%", px)) + u(22);
        ws.push_back(cw);
        w += cw;
    }
    rect(0, 0, w, h, kNight0, 0.86f);
    float x = 0;
    for (size_t i = 0; i < cells.size(); ++i) {
        const PerfCell& c = cells[i];
        if (i) rect(std::round(x), 0, std::max(1.0f, u(1)), h, kMist2, 0.5f);
        const float lw = measure(c.label, lab, XBOLD, 100);
        text(c.label, x + u(11), (h - lab * 1.2f) / 2 + u(1), lab, XBOLD, kMist, 1, 0, false, 100);
        plain(c.value, x + u(11) + lw + u(7), (h - px * 1.25f) / 2, px, c.colour, 1);
        x += ws[i];
    }
    return h;
}

struct GraphRow {
    std::string label, value;
    const perfstats::Series* data = nullptr;
    float top = 100;  // the value at the graph's upper edge
    uint32_t colour = kAqua;
};

inline float graphPanelWidth() { return u(310); }

// A panel of graphs, the last minute of each, the newest reading at the right edge. Returns its height.
inline float graphPanel(float x, float y, const std::string& title, const std::vector<GraphRow>& rows) {
    const float w = graphPanelWidth(), head = u(34), rowH = u(50), gh = std::round(u(26)), px = std::round(u(15));
    const float h = head + rowH * static_cast<float>(rows.size()) + u(6);
    rect(x, y, w, h, kNight0, 0.86f);
    rect(x, y, u(3), h, kAqua, 1);
    text(title, x + u(12), y + u(8), u(18), BLACK_IT, kSand, 1, 0, false, 40);
    text("60 S", x + w - u(12), y + u(12), u(12), SEMI, kMist2, 1, 2, false, 100);
    float ry = y + head;
    const float gx = std::round(x + u(12)), gw = std::round(w - u(24));
    for (const GraphRow& r : rows) {
        text(r.label, gx, ry + u(2), u(13), SEMI, kMist, 1, 0, false, 100);
        plain(r.value, gx + gw - plainMeasure(r.value, px), ry - u(1), px, kSand, 1);
        const float gy = std::round(ry + u(19)), base = gy + gh;
        rect(gx, gy, gw, gh, 0xFFFFFF, 0.05f);
        if (r.data) {
            const auto& v = r.data->v;
            const size_t n = v.size(), gap = perfstats::kReadings - std::min(n, perfstats::kReadings);
            const auto at = [&](size_t i) { return std::round(gx + gw * static_cast<float>(gap + i) / perfstats::kReadings); };
            const auto tall = [&](size_t i) {
                return v[i] < 0 ? -1.0f : std::max(u(1), std::round(gh * std::clamp(v[i] / std::max(r.top, 1e-3f), 0.0f, 1.0f)));
            };
            for (size_t i = 0; i < n;) {
                size_t j = i + 1;
                const float t = tall(i);
                while (j < n && tall(j) == t) ++j;  // a level run is one rectangle
                if (t >= 0) {
                    const float cap = std::min(t, std::max(1.0f, std::round(u(2))));
                    rect(at(i), base - t, at(j) - at(i), cap, r.colour, 1);
                    if (t > cap) rect(at(i), base - t + cap, at(j) - at(i), t - cap, r.colour, 0.35f);
                }
                i = j;
            }
        }
        ry += rowH;
    }
    return h;
}

inline uint32_t highIsBad(float v, float warn, float bad) { return v < 0 ? kMist2 : v >= bad ? kDanger : v >= warn ? kWarn : kSand; }

}  // namespace kit
