#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "viewport.h"

namespace vimp::nui {

struct BgraRect {
    int x{}, y{}, width{}, height{};
};

// Single-threaded staging for CEF's transient, tightly packed,
// top-down premultiplied BGRA buffers. Bounds are physical pixels.
class BgraStaging {
public:
    explicit BgraStaging(std::size_t max_pixels = kMaxViewPixels);

    // True means the output should be republished. Invalid input is ignored.
    bool set_view(const void* data, int width, int height);
    bool set_popup_bounds(BgraRect bounds);
    bool set_popup_visible(bool visible);
    bool set_popup(const void* data, int width, int height);

    int width() const { return width_; }
    int height() const { return height_; }
    // Borrow until the next staging event; the no-popup path returns the owned view directly.
    const std::vector<std::uint8_t>& pixels() const { return output_.empty() ? view_ : output_; }

private:
    std::size_t byte_count(int width, int height) const;
    bool rebuild_popup();

    const std::size_t max_pixels_;
    int width_{}, height_{};
    BgraRect popup_bounds_{};
    bool popup_visible_{};
    int popup_width_{}, popup_height_{};
    std::vector<std::uint8_t> view_, popup_, output_;
};

} // namespace vimp::nui
