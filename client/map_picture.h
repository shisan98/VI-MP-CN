#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// A resource's own picture on a pause-map tab. The game looks sidebar pictures up by a 64-bit key: we put the picture
// in its texture store under a key of ours, and answer that key when the sidebar asks for it.
namespace map_picture {
constexpr uint32_t kSide = 128;     // The texture a tab picture becomes.
constexpr uint32_t kInset = 26;     // Clear border, as wide as around the game's own tab icons.
constexpr uint32_t kMaxSide = 1024;            // Of the file, per side.
constexpr std::size_t kMaxFile = 1024 * 1024;  // Of the file, in bytes.
constexpr uint32_t kCapacity = 64;  // Different pictures in one session. The same picture counts once.

// A path to a PNG, not a key or the name of one of the game's pictures (those have no dot).
inline bool isFile(std::string_view icon) {
    if (icon.size() < 5 || icon.size() > 128) return false;
    const auto ext = icon.substr(icon.size() - 4);
    const auto low = [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; };
    return ext[0] == '.' && low(ext[1]) == 'p' && low(ext[2]) == 'n' && low(ext[3]) == 'g';
}

inline uint64_t digest(const std::vector<uint8_t>& bytes) {
    uint64_t h = 14695981039346656037ull;
    for (const uint8_t b : bytes) h = (h ^ b) * 1099511628211ull;
    return h;
}

// Fits straight-alpha RGBA into the middle of a clear kSide square, keeping its proportions. Colours are weighed by
// their alpha, so clear pixels do not darken the edge. A large picture is averaged over the area each pixel covers.
// Clear pixels stay white: the game filters the texture, and a black border would show as a dark line.
inline bool fit(const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, std::vector<uint8_t>& out) {
    if (!w || !h || w > kMaxSide || h > kMaxSide || rgba.size() != std::size_t(w) * h * 4) return false;
    constexpr uint32_t inner = kSide - 2 * kInset;
    const double scale = (std::min)(double(inner) / w, double(inner) / h);
    const auto side = [&](uint32_t n) {
        return static_cast<uint32_t>(std::clamp<long>(std::lround(n * scale), 1, long(inner)));
    };
    const uint32_t tw = side(w), th = side(h);
    const uint32_t left = kInset + (inner - tw) / 2, top = kInset + (inner - th) / 2;
    out.assign(std::size_t(kSide) * kSide * 4, 255);
    for (std::size_t i = 3; i < out.size(); i += 4) out[i] = 0;
    for (uint32_t y = 0; y < th; ++y) {
        const double y0 = double(y) * h / th, y1 = double(y + 1) * h / th;
        for (uint32_t x = 0; x < tw; ++x) {
            const double x0 = double(x) * w / tw, x1 = double(x + 1) * w / tw;
            double sum[4]{}, area = 0;
            for (uint32_t sy = uint32_t(y0); sy < h && sy < y1; ++sy) {
                const double cover = (std::min)(y1, sy + 1.0) - (std::max)(y0, double(sy));
                for (uint32_t sx = uint32_t(x0); sx < w && sx < x1; ++sx) {
                    const double part = cover * ((std::min)(x1, sx + 1.0) - (std::max)(x0, double(sx)));
                    if (part <= 0) continue;
                    const uint8_t* p = &rgba[(std::size_t(sy) * w + sx) * 4];
                    for (int c = 0; c < 3; ++c) sum[c] += part * p[c] * p[3];
                    sum[3] += part * p[3];
                    area += part;
                }
            }
            if (sum[3] <= 0 || area <= 0) continue;
            uint8_t* to = &out[(std::size_t(top + y) * kSide + left + x) * 4];
            for (int c = 0; c < 3; ++c) to[c] = uint8_t(std::clamp<long>(std::lround(sum[c] / sum[3]), 0, 255));
            to[3] = uint8_t(std::clamp<long>(std::lround(sum[3] / area), 0, 255));
        }
    }
    return true;
}

// Null on success. A failure leaves the rest of the map as it was: tabs keep the game's own icons.
const char* init(uintptr_t image, uint32_t build, void (*log)(const char*)) noexcept;

// The key of the picture in `png`, for Request::icon. On the script thread. Null on success, or the reason.
// A picture stays for the session, because an open map can still draw it after its resource stopped.
const char* add(std::string_view png, uint64_t& key) noexcept;
}  // namespace map_picture
