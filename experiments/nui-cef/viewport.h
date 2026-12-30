#pragma once

#include <cmath>
#include <cstddef>

namespace vimp::nui {

// The largest picture the launcher takes, in device pixels: DCI 8K. Keep equal to MAX_DIRECT_PIXELS in
// cli/src/nui_surface.rs. Only the area counts, so 16:10, ultrawide and portrait displays fit.
constexpr std::size_t kMaxViewPixels = 8192u * 4320u;
constexpr int kMaxViewDip = 8192; // each side, as valid_viewport in cli/src/nui_cef_bridge.rs

inline bool viewport_ok(int width_dip, int height_dip, float scale) {
    if (width_dip <= 0 || height_dip <= 0 || width_dip > kMaxViewDip || height_dip > kMaxViewDip) return false;
    if (!std::isfinite(scale) || scale < 0.5f || scale > 4.0f) return false;
    const double s = static_cast<double>(scale);
    return std::ceil(width_dip * s) * std::ceil(height_dip * s) <= static_cast<double>(kMaxViewPixels);
}

} // namespace vimp::nui
