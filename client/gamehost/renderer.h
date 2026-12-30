// VI:MP's 2D HUD drawing interface. The linked target provides the implementation:
// the host in the game, GDI+ in ui_preview, or a recorder in a host contract test.
#pragma once
#include <cstdint>

namespace vimp::gamehost {
struct GameRenderer {
    // Draw in submission order in the current overlay frame. Coordinates and
    // extents are normalized, top-left origin. Colours are 0xRRGGBBAA.
    static void rect(float x, float y, float w, float h, std::uint32_t rgba);
    // `align`: 0 left, 1 centre, 2 right; plus kMono for the fixed-width face (Consolas).
    static constexpr int kMono = 4;
    static void text(const char* utf8, float x, float y, float size, std::uint32_t rgba, int align);
    // Preserve the backend's integer texture handles (zero is valid, -1 is failure).
    static int loadTexture(const char* utf8Path);
    static void image(int texture, float x, float y, float w, float h, float opacity);
};
}  // namespace vimp::gamehost
