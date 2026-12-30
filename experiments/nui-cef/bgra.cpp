#include "bgra.h"

#include <algorithm>
#include <cstring>
#include <limits>

namespace vimp::nui {
namespace {

bool same(BgraRect a, BgraRect b) {
    return a.x == b.x && a.y == b.y && a.width == b.width && a.height == b.height;
}

void blend_pixel(std::uint8_t* dest, const std::uint8_t* src) {
    const unsigned alpha = src[3];
    if (!alpha) return;
    if (alpha == 255) {
        std::memcpy(dest, src, 4);
        return;
    }
    for (int k = 0; k < 4; ++k) {
        const unsigned value = src[k] + (dest[k] * (255u - alpha) + 127u) / 255u;
        dest[k] = static_cast<std::uint8_t>(std::min(255u, value));
    }
}

} // namespace

BgraStaging::BgraStaging(std::size_t max_pixels) : max_pixels_(max_pixels) {}

std::size_t BgraStaging::byte_count(int width, int height) const {
    if (width <= 0 || height <= 0) return 0;
    const auto w = static_cast<std::size_t>(width);
    const auto h = static_cast<std::size_t>(height);
    const auto pixel_limit = std::min(max_pixels_, std::numeric_limits<std::size_t>::max() / 4);
    if (w > pixel_limit / h) return 0;
    return w * h * 4;
}

bool BgraStaging::set_view(const void* data, int width, int height) {
    const auto size = byte_count(width, height);
    if (!data || !size) return false;
    const bool resized = width_ != width || height_ != height;
    if (!resized && std::memcmp(view_.data(), data, size) == 0) return false;
    if (resized && !view_.empty()) {
        // Reject the previous scale's popup until CEF paints it anew.
        popup_.clear();
        popup_width_ = popup_height_ = 0;
    }
    const auto* src = static_cast<const std::uint8_t*>(data);
    view_.assign(src, src + size);
    width_ = width;
    height_ = height;
    rebuild_popup();
    return true;
}

bool BgraStaging::set_popup_bounds(BgraRect bounds) {
    if (bounds.width <= 0 || bounds.height <= 0) bounds = {};
    if (same(bounds, popup_bounds_)) return false;
    // A pure move can reuse pixels; an extent change requires a fresh paint.
    if (bounds.width != popup_bounds_.width || bounds.height != popup_bounds_.height) {
        popup_.clear();
        popup_width_ = popup_height_ = 0;
    }
    popup_bounds_ = bounds;
    return rebuild_popup();
}

bool BgraStaging::set_popup_visible(bool visible) {
    if (visible == popup_visible_) return false;
    popup_visible_ = visible;
    if (!visible) {
        popup_.clear();
        popup_width_ = popup_height_ = 0;
    }
    return rebuild_popup();
}

bool BgraStaging::set_popup(const void* data, int width, int height) {
    const auto size = byte_count(width, height);
    if (!popup_visible_ || !data || !size || width != popup_bounds_.width ||
        height != popup_bounds_.height) return false;
    if (popup_.size() == size && std::memcmp(popup_.data(), data, size) == 0) return false;
    const auto* src = static_cast<const std::uint8_t*>(data);
    popup_.assign(src, src + size);
    popup_width_ = width;
    popup_height_ = height;
    return rebuild_popup();
}

bool BgraStaging::rebuild_popup() {
    const bool was_composited = !output_.empty();
    if (view_.empty() || !popup_visible_ || popup_.empty()) {
        // Keep capacity for the next popup, but expose the existing base pixels directly.
        output_.clear();
        return was_composited;
    }
    // Use wide sums: callbacks can specify a partly off-screen rectangle and
    // int addition would overflow for a large origin.
    const std::int64_t x0 = popup_bounds_.x, y0 = popup_bounds_.y;
    const auto left = std::max<std::int64_t>(0, x0);
    const auto right = std::min<std::int64_t>(width_, x0 + popup_width_);
    const auto top = std::max<std::int64_t>(0, y0);
    const auto bottom = std::min<std::int64_t>(height_, y0 + popup_height_);
    if (right <= left || bottom <= top) {
        output_.clear();
        return was_composited;
    }
    output_ = view_;
    for (auto y = top; y < bottom; ++y) {
        for (auto x = left; x < right; ++x) {
            const auto di = (static_cast<std::size_t>(y) * static_cast<std::size_t>(width_) + static_cast<std::size_t>(x)) * 4;
            const auto si = (static_cast<std::size_t>(y - y0) * static_cast<std::size_t>(popup_width_) + static_cast<std::size_t>(x - x0)) * 4;
            blend_pixel(output_.data() + di, popup_.data() + si);
        }
    }
    return true;
}

} // namespace vimp::nui
