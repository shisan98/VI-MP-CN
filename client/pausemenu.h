// pausemenu: a VI:MP entry in the game's own pause menu (Escape), drawn by the game in its own style.
//
// The pause menu has no native to add an entry. modsdk (https://git.gtahub.st/jack/mod-sdk, MIT) found how the game
// builds it, and we take its builder (third_party/modsdk: pause_menu, rbf) and do what its two hooks do
// (game/gta6/mods_menu_hooks.cpp there), on game build 1.0.2.1 only (docs/ENGINE-ADDRESSES.md, "Pause menu"):
// - the game reads the pause menu's layout (pause_menu/screens/root/pause_menu_main, an RBF0 document) each time the
//   menu opens, through one function: we hand it the layout with a "VI:MP" entry after Settings, built from the
//   pages as they are at that moment;
// - the menu's entries post interface script events on the PAUSE_MENU channel through another function: the events
//   of our entries are ours, the game never sees them.
// Entries are text only: an action (selected), or a choice stepped with left and right.
//
// Nothing is hooked when the build or either function's first bytes are not the ones we know, or when modsdk's own
// loader (modsdk.dll) is in the game: it hooks the same two functions for its Mods entry, and a player who has it
// keeps it as it was. Each case is one line in vimp.log ("pause menu:").
//
// Threads: pages() runs on the thread that reads the layout; event() on the game's interface thread. Neither should
// touch the game: keep what they need, and act on it on the script thread.
#pragma once
#include <cstdint>
#include <functional>
#include <vector>

#include "third_party/modsdk/pause_menu.h"

namespace pausemenu {

namespace pm = modsdk::pause_menu;

using LogFn = void (*)(const char* line);

struct Hooks {
    std::function<std::vector<pm::Page>()> pages;  // the VI:MP entry's pages, now
    std::function<void(const pm::Event&)> event;   // an entry of the last pages built was selected or stepped
};

// gameBase: the game's module; build: its build stamp. False (and logged) when it stays off.
bool start(uintptr_t gameBase, uint32_t build, LogFn log, Hooks hooks);
bool on();
// The game's functions back as they were: before vimp.dll goes while the game goes on.
void stop();

}  // namespace pausemenu
