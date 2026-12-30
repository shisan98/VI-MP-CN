// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, core/pause_menu.h), MIT, Copyright (c) 2026
// The modsdk authors (LICENSE here). VI:MP: the Mods entry is called VI:MP and its events VIMP_<page>_<entry>; changes marked "VI:MP:".
// The Mods menu in GTA VI's pause menu: built into the game's own layout of the
// pause menu (pause_menu/screens/root/pause_menu_main, an RBF0 document) when
// the game streams it in, and the events its entries send back.
//
// What the built layout holds, all made from the game's own elements:
// - a "Mods" entry after Settings in the main list (a copy of Settings), which
//   opens the subscreen SS_Modsdk_Mods;
// - SS_Modsdk_Mods (a copy of Game's subscreen, SS_SaveGame_Index_Open): one
//   entry per page, each opening that page's subscreen SS_Modsdk_Page_<n>;
// - inside SS_Modsdk_Mods (the game keeps subscreens open as the layout nests
//   them, so B on a page goes back to the Mods list), one subscreen per page
//   with the page's entries:
//   - an action sends the script event MODSDK_<page>_<entry> when selected;
//   - a choice shows one of its labels and steps through them with left and
//     right, sending MODSDK_<page>_<entry> with the direction on each step.
//     The game's adjustable behaviour keeps the index; its starting index and
//     step come from hidden rectangles' Alpha, which the layout can set (the
//     behaviour's Value and Step are not fields a layout can give).
//
// The game reads the layout again each time the pause menu opens, and a choice
// starts at its Entry::index: build from the values the entries have now.
//
// Toggles and numbers are choices: ["Off", "On"], or each step's text.
// Events arrive on the PAUSE_MENU channel of the game's UI script events;
// decode() says which entry sent one.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace modsdk::pause_menu {

// A choice has 2 to this many labels (its index is kept in an Alpha).
constexpr size_t kMostChoices = 101;

struct Entry {
    enum class Kind { Action, Choice };
    Kind kind = Kind::Action;
    std::string label;
    std::vector<std::string> choices;  // a choice's labels, in order
    int index = 0;                     // the label a choice shows first
    bool wrap = true;                  // past the last label comes the first
};

struct Page {
    std::string title;
    std::vector<Entry> entries;
    bool main = false;  // VI:MP: its entry is in the main list itself, after the VI:MP one, not inside it
                        // (with only such pages there is no VI:MP entry)
    std::string icon = {};  // VI:MP: a main page's icon, of the game's pausemenu_textures ("" keeps Settings'); it has a
                        // second one for the entry in focus, <icon>_focus
};

// The game's hash of a name: one-at-a-time over the lowercased name.
uint32_t name_hash(std::string_view name);

// The script event an entry sends: VIMP_<page>_<entry> (VI:MP: was MODSDK_<page>_<entry>).
std::string event_name(size_t page, size_t entry);

// Builds the pause menu with the Mods menu from the game's own layout.
// Fails (and says why) when `original` is not the pause menu we know or a page
// does not fit (a choice with fewer than 2 or more than kMostChoices labels).
bool build(const uint8_t* original, size_t size, const std::vector<Page>& pages, std::vector<uint8_t>& out,
           std::string* error);

// The UI script event channel the entries send on (PAUSE_MENU).
constexpr uint32_t kChannel = 0x01C46AD2;

struct Event {
    enum class Kind { None, Select, Adjust };
    Kind kind = Kind::None;
    size_t page = 0;
    size_t entry = 0;
    int direction = 0;  // Adjust: +1 or -1
};

// What a UI script event says, given its channel and its payload's first three
// words ({kind, direction or index, event hash}); None when it is not ours.
Event decode(uint32_t channel, const uint32_t payload[3], const std::vector<Page>& pages);

// A choice's index after one step in `direction`, as the game's behaviour
// moves it: wrapping, or stopping at the ends.
int step(const Entry& entry, int index, int direction);

}  // namespace modsdk::pause_menu
