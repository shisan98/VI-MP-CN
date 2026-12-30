// The game's own map screen (M, and the map of the pause menu): what a resource may hide of it, and where the name of a
// blip under the mouse is written.
//
// The game builds that screen from two layout documents (RBF0) each time the map opens, and reads them through one
// function, the one pausemenu.cpp hooks: `map_scripted/screens/map_scripted_main` and
// `map_scripted/screens/map_scripted_overlay`. We hand it each of them with small changes, made in the game's own
// bytes (nothing of the game is in this repository):
// - the Brief and Progress pages of the bar on top and the money counters go when a resource hides them;
// - the name of the blip under the cursor stands beside the cursor. The game writes it at the middle of the screen,
//   where the cursor of a controller always is; the mouse moves the cursor away from there.
//
// A document that is not the one we know is left as it is (one line in vimp.log).
#pragma once
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace map_layout {

inline constexpr uint32_t kBrief = 1, kProgress = 2, kCash = 4;  // what can be hidden

// Past this place on the game's 3840 wide canvas the name goes on the cursor's left, or it would leave the screen.
inline constexpr double kCaptionFlip = 2750;

enum class Screen { None, Main, Overlay };
Screen which(const uint8_t* data, size_t size);
// The document with our changes; `hidden` is made of the bits above. False (and why) leaves the game's own.
bool build(const uint8_t* data, size_t size, uint32_t hidden, std::vector<uint8_t>& out, std::string* error);

// What the resources asked for ("brief", "progress", "cash"), from the next time the map opens. Each owner's own: an
// element is hidden while any of them hides it.
const char* setVisible(const void* owner, std::string_view element, bool visible);
void release(const void* owner);
uint32_t hidden();

}  // namespace map_layout
