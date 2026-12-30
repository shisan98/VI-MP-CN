#include "bgra.h"

#include <array>
#include <cmath>
#include <cstdlib>
#include <iostream>
#include <limits>

namespace {
using vimp::nui::BgraStaging;
using Pixel = std::array<std::uint8_t, 4>;

void check(bool condition, const char* explanation) {
    if (!condition) {
        std::cerr << explanation << '\n';
        std::exit(1);
    }
}

Pixel pixel(const BgraStaging& surface, int x, int y) {
    const auto i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(surface.width()) + static_cast<std::size_t>(x)) * 4;
    const auto& data = surface.pixels();
    return {data.at(i), data.at(i + 1), data.at(i + 2), data.at(i + 3)};
}

void paint_and_popup() {
    BgraStaging surface;
    const std::array<Pixel, 6> base{{
        {10, 20, 30, 255}, {10, 20, 30, 255}, {10, 20, 30, 255},
        {10, 20, 30, 255}, {10, 20, 30, 255}, {10, 20, 30, 255}
    }};
    const std::array<Pixel, 4> popup{{
        {0, 128, 0, 128}, {128, 0, 0, 128}, {0, 0, 200, 255}, {0, 0, 0, 0}
    }};
    check(surface.set_view(base.data(), 3, 2), "initial view publishes");
    check(!surface.set_view(base.data(), 3, 2), "same view not duplicated");
    check(!surface.set_popup(popup.data(), 2, 2), "hidden popup ignored");
    const auto* base_view = surface.pixels().data();
    check(!surface.set_popup_bounds({-1, 0, 2, 2}), "unpainted bounds don't republish");
    check(!surface.set_popup_visible(true), "show before paint doesn't republish");
    check(surface.pixels().data() == base_view, "no-popup output stays on base backing storage");
    check(surface.set_popup(popup.data(), 2, 2), "popup publishes");
    check(surface.pixels().data() != base_view, "only a visible popup needs a separate composite");
    check(!surface.set_popup(popup.data(), 2, 2), "same popup not duplicated");
    check(pixel(surface, 0, 0) == Pixel{133, 10, 15, 255}, "negative x clips to second popup pixel with premultiplied blend");
    check(pixel(surface, 0, 1) == base[0], "fully transparent popup leaves base intact");
    check(pixel(surface, 1, 0) == base[0], "popup doesn't leak to neighbor");
    std::array<Pixel, 6> next = base;
    next[0] = {0, 0, 0, 0};
    check(surface.set_view(next.data(), 3, 2), "base updates underneath popup");
    check(pixel(surface, 0, 0) == Pixel{128, 0, 0, 128}, "composed alpha preserves transparency");
    check(surface.set_popup_bounds({2, 0, 2, 2}), "move reuses paint");
    check(pixel(surface, 0, 0) == Pixel{0, 0, 0, 0}, "move restores latest base");
    check(pixel(surface, 2, 1) == popup[2], "bottom-right clips and preserves opaque popup");
    check(surface.set_popup_visible(false), "hide publishes");
    check(pixel(surface, 2, 1) == base[0], "hide restores base");
    check(surface.pixels().data() == base_view, "hide returns to the base backing storage");
    check(!surface.set_popup_visible(true), "show without fresh pixels doesn't republish");
    check(pixel(surface, 2, 1) == base[0], "show doesn't resurrect previous paint");
    check(!surface.set_popup(popup.data(), 1, 2), "old size paint ignored");
}

void dimensions_and_extremes() {
    BgraStaging surface(9);
    const std::array<Pixel, 9> base{};
    const Pixel popup{0, 0, 128, 128};
    check(!surface.set_view(nullptr, 1, 1), "null denied");
    check(!surface.set_view(base.data(), -1, 1), "negative denied");
    check(!surface.set_view(base.data(), 2, 5), "pixel limit enforced");
    check(!surface.set_view(base.data(), std::numeric_limits<int>::max(), std::numeric_limits<int>::max()), "huge dimensions rejected before access");
    surface.set_popup_bounds({0, 0, 1, 1});
    surface.set_popup_visible(true);
    check(!surface.set_popup(&popup, 1, 1), "allows staging popup before base; no output yet");
    check(surface.set_view(base.data(), 3, 3), "max-size accepted");
    check(pixel(surface, 0, 0) == popup, "first view retains pre-staged popup");
    check(surface.set_view(base.data(), 2, 3), "resized view publishes");
    check(surface.width() == 2 && surface.height() == 3 && surface.pixels().size() == 24, "resize updates dimensions and layout");
    check(pixel(surface, 0, 0) == Pixel{}, "resize discards previous popup");
    surface.set_popup_bounds({std::numeric_limits<int>::max(), std::numeric_limits<int>::max(), 1, 1});
    const auto* base_view = surface.pixels().data();
    check(!surface.set_popup(&popup, 1, 1), "offscreen popup paint does not need a composite");
    check(surface.pixels().data() == base_view, "offscreen popup still publishes directly from base storage");
    check(pixel(surface, 0, 0) == Pixel{}, "offscreen popup cannot modify view");
    check(surface.set_popup_bounds({1, 1, 1, 1}), "moving back into view uses the staged popup");
    check(pixel(surface, 1, 1) == popup, "staged offscreen paint blends after entering view");
    check(surface.set_popup_bounds({std::numeric_limits<int>::min(), std::numeric_limits<int>::min(), 1, 1}),
        "moving entirely out of view removes previous pixels");
    check(surface.pixels().data() == base_view, "moving offscreen returns to the base backing storage");
    check(pixel(surface, 1, 1) == Pixel{}, "negative offscreen popup clears its previous location");
}

void viewports() {
    using vimp::nui::viewport_ok;
    struct Display { int width, height; };
    // As cli/src/nui.rs asks: the game's client area over the monitor's scale, rounded to whole DIPs.
    for (const Display d : {Display{1920, 1080}, {3840, 2160}, {3840, 2400}, {2160, 3840}, {5120, 1440}, {5120, 2880},
                            {6016, 3384}, {7680, 2160}, {7680, 4320}}) {
        for (const double scale : {1.0, 1.25, 1.5, 1.75, 2.0, 2.25, 2.5, 3.0, 4.0}) {
            check(viewport_ok(static_cast<int>(std::lround(d.width / scale)), static_cast<int>(std::lround(d.height / scale)),
                              static_cast<float>(scale)), "a real display's size accepted at every Windows scale");
        }
    }
    check(viewport_ok(8192, 4320, 1.0f), "largest picture accepted");
    check(!viewport_ok(8192, 4321, 1.0f), "one row over the pixel budget denied");
    check(!viewport_ok(8193, 1, 1.0f) && !viewport_ok(1, 8193, 1.0f), "side limit enforced");
    check(!viewport_ok(8192, 8192, 4.0f), "scale counts against the pixel budget");
    check(!viewport_ok(0, 1080, 1.0f) && !viewport_ok(1920, -1, 1.0f), "empty viewport denied");
    check(!viewport_ok(1920, 1080, 0.25f) && !viewport_ok(1920, 1080, 5.0f) &&
        !viewport_ok(1920, 1080, std::numeric_limits<float>::infinity()) &&
        !viewport_ok(1920, 1080, std::numeric_limits<float>::quiet_NaN()), "scale out of range denied");
}

} // namespace

int main() {
    viewports();
    paint_and_popup();
    dimensions_and_extremes();
    std::cout << "BGRA staging tests passed\n";
}
