// dui_surface.h: the pictures of the DUIs (CreateDui, nui.h) on their way into the game's textures.
//
// Each DUI is a browser page of its own in vimp.exe (cli/src/dui.rs), captured into a shared section like the resource
// pages' (nui_surface.h: three slots, the reader always has a whole picture). One thread here takes each new picture and
// gives it to the DUI's slot in page_texture.h, which copies it into the game's textures of its size. Nothing runs until
// a script calls CreateDui.
#pragma once
#include <cstdint>
#include <string>

namespace duisurf {

// The part of a w x h picture shown in a texture of tw x th, for the size this client chooses (below): the middle of it
// at its own size, so that nothing is scaled.
struct Size {
    uint32_t w = 0, h = 0;
};
constexpr int kSizes = 16;
// A texture size for a DUI of w x h, the `n`th to try (0 to kSizes - 1). Textures are told apart by their size, so each
// DUI needs its own, and none of the usual ones: the game's own textures of 1280 x 720 must not get the page. So a
// few pixels less than the DUI, which go from its edges. {0, 0}: too small for that.
inline Size textureSize(uint32_t w, uint32_t h, int n) {
    const uint32_t dx = 2 + 2 * static_cast<uint32_t>(n % 4) + (w & 1), dy = 2 + 2 * static_cast<uint32_t>(n / 4) + (h & 1);
    if (n < 0 || n >= kSizes || w < dx + 16 || h < dy + 16) return {};
    return {w - dx, h - dy};
}

// On the script thread. `index`: 0 to pagetex::kDuiSlots - 1. A new section of the DUI's pictures (one for each size).
void open(int index, const std::string& section, uint32_t w, uint32_t h, const std::string& frameEvent);
void close(int index);
// pagetex::set() was called for its slot: the picture it has goes there again.
void again(int index);
// vimp.dll is being unloaded (DllMain): the thread ends. No lock, no allocation.
void stop();

}  // namespace duisurf
