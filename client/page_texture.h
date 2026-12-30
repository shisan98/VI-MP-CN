// page_texture.h: a rectangle of the resource pages shown in a texture of the game (SetVimpPageTexture), so that a
// phone, a television or a billboard in the world shows a page, behind the fingers and in the light of the scene.
//
// The script makes the texture with the game's own natives: _ALLOCATE_RENDER_TARGET (N_0x1c97bb4b57671734) with a
// size nothing else has, _UPDATE_RENDER_TARGET_ON_ENTITY (N_0x8322b5196d98c143) puts it on the object's screen, and
// SET_TEXT_RENDER_ID selects it each frame so that the game renders it. Here, when the game ends rendering a texture
// of that size (the barrier out of the render target state), the page's rectangle is copied into it, in the game's
// own command list. A copy changes no state of the list, so the game goes on as if nothing had happened. A texture the
// game then only reads (a phone's screen is drawn once) gets each new picture in a command list of ours, submitted
// ahead of the game's on its queue. The same rectangle is left out of the pages drawn over the screen.
//
// A Direct3D 12 command list has a method table of its own while it records (made by Reset) and its class's table
// while it is closed. So: the classes are learnt from the lists the game submits (ExecuteCommandLists), Reset is
// hooked there, and each Reset hooks the two barrier methods in the list's own table. Nothing is hooked until a
// script calls SetVimpPageTexture.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>

#include "nui_surface.h"

namespace pagetex {

constexpr uint32_t kMinSide = 16, kMaxSide = 4096;
// Rectangles at once, each with textures of its own size (a phone, an ATM, the televisions near the player).
constexpr int kSlots = 4;
// After those, one for each DUI (CreateDui, dui_surface.h): its picture comes from a browser of its own with feed(), so
// nothing is left out of the pages over the screen, and SetVimpPageTexture's slots stay free.
constexpr int kDuiSlots = 8, kAllSlots = kSlots + kDuiSlots;

// What a script asked for: a rectangle in fractions of the page, and the size of the textures that get it.
struct Ask {
    float x = 0, y = 0, w = 0, h = 0;
    uint32_t tw = 0, th = 0;
};
inline bool valid(const Ask& a) {
    const auto in = [](float v) { return std::isfinite(v) && v >= 0.0f && v <= 1.0f; };
    return in(a.x) && in(a.y) && in(a.w) && in(a.h) && a.w > 0 && a.h > 0 && a.x + a.w <= 1.0001f && a.y + a.h <= 1.0001f &&
           a.tw >= kMinSide && a.tw <= kMaxSide && a.th >= kMinSide && a.th <= kMaxSide;
}
// The rectangle in pixels of a page picture of w x h.
inline nuisurf::Rect pixels(const Ask& a, uint32_t w, uint32_t h) {
    const auto at = [](float f, uint32_t n) {
        return std::clamp(static_cast<int32_t>(std::lround(f * static_cast<float>(n))), 0, static_cast<int32_t>(n));
    };
    return nuisurf::Rect{at(a.x, w), at(a.y, h), at(a.x + a.w, w), at(a.y + a.h, h)};
}
inline nuisurf::Rect cross(const nuisurf::Rect& a, const nuisurf::Rect& b) {
    return nuisurf::Rect{(std::max)(a.left, b.left), (std::max)(a.top, b.top), (std::min)(a.right, b.right), (std::min)(a.bottom, b.bottom)};
}
// Clears the part of `hole` inside `area` in a copy of `area` of the page (`dst` is the copy's first byte).
inline void punch(uint8_t* dst, size_t pitch, const nuisurf::Rect& area, const nuisurf::Rect& hole) {
    const nuisurf::Rect c = cross(area, hole);
    if (c.empty()) return;
    for (int32_t y = c.top; y < c.bottom; ++y)
        std::memset(dst + static_cast<size_t>(y - area.top) * pitch + static_cast<size_t>(c.left - area.left) * 4, 0,
                    static_cast<size_t>(c.right - c.left) * 4);
}
// `src` (a rectangle of the page, BGRA with premultiplied alpha) at tw x th over black, opaque. The same size is
// copied as it is; another one is sampled linearly.
void scale(const uint8_t* page, size_t stride, const nuisurf::Rect& src, uint32_t* out, uint32_t tw, uint32_t th);

// ---- the running part (page_texture.cpp) ----------------------------------------------------------------------
// On the script thread. False and `why` when the game's lists cannot be hooked, or another slot has textures of that
// size. `slot` is 0 to kAllSlots - 1; without it, slot 0.
bool set(int slot, const Ask& a, std::string& why);
bool set(const Ask& a, std::string& why);
// Copies a second into a texture the game only reads (default 30; tuning while this is tried in the game).
void setRate(int slot, uint32_t perSecond);
void setRate(uint32_t perSecond);
// The texture is forgotten here (and its reference dropped): the script frees it after this.
void clear(int slot);
void clear();  // every slot of the pages
// Paused: the rectangle is drawn over the screen again and no new picture goes into the texture, which stays known,
// so resuming needs no new render of it. For a screen that is always on (a television) while another page of the
// resource is in front, where the left-out rectangle would cut a hole in that page.
void pause(int slot, bool paused);
void pause(bool paused);  // every slot of the pages
// Textures written since set() (a script can tell that its screen shows the page).
uint32_t copies(int slot);
uint32_t copies();  // slot 0
// One line on what happened since set() (GetVimpPageTextureInfo).
std::string info();

// For whoever draws the pages (nui_frame.cpp, nui_surface.cpp), on its thread. A new epoch: the rectangle changed,
// so the whole page is drawn again and picture() is called with all of it.
uint32_t epoch();
// The rectangles left out of the pages now (one a slot on and not paused), at most kSlots. hole(): the first.
int holes(uint32_t w, uint32_t h, nuisurf::Rect* out);
bool hole(uint32_t w, uint32_t h, nuisurf::Rect& out);
void picture(const uint8_t* page, uint32_t w, uint32_t h, const nuisurf::Rect& dirty);
// A new picture of a DUI's slot (BGRA, w x h, rows one after another), from any one thread. A slot that is off takes
// nothing: after set(), the picture is to be given again.
void feed(int slot, const uint8_t* bits, uint32_t w, uint32_t h);

// vimp.dll is being unloaded: every method of ours is taken out of the tables again.
void stop();

#ifdef VIMP_NUI_TEST
uint32_t pixelForTest(int slot, uint32_t x, uint32_t y);  // of the picture waiting for the textures; 0 without one
#endif

}  // namespace pagetex
