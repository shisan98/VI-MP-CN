// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, tests/test_pause_menu.cpp), MIT, Copyright (c)
// 2026 The modsdk authors (LICENSE here). VI:MP: without the Mods menu's own pages (mods_menu), with our names and
// VIMP_SAMPLE_PAUSE_MENU.
// The Mods menu builder and its events. The build itself needs the game's pause
// menu layout: VIMP_SAMPLE_PAUSE_MENU names it (a file the player extracted
// from their own copy; nothing of the game is in this repository).

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "pause_menu.h"
#include "rbf.h"

namespace pm = modsdk::pause_menu;
using modsdk::rbf::Node;

namespace {

int g_failures = 0;
int g_checks = 0;

void check(bool ok, const std::string& what) {
    ++g_checks;
    if (!ok) {
        ++g_failures;
        std::printf("FAIL: %s\n", what.c_str());
    }
}

std::vector<pm::Page> sample_pages() {
    pm::Entry action;
    action.label = "Say hello";
    pm::Entry toggle;
    toggle.kind = pm::Entry::Kind::Choice;
    toggle.label = "Enabled";
    toggle.choices = {"Off", "On"};
    toggle.index = 1;
    pm::Entry number;
    number.kind = pm::Entry::Kind::Choice;
    number.label = "Speed";
    for (int i = 0; i <= 10; ++i) number.choices.push_back(std::to_string(i));
    number.index = 5;
    number.wrap = false;
    return {pm::Page{"First mod", {toggle, action, number}}, pm::Page{"Second mod", {action}}};
}

void test_names() {
    check(pm::name_hash("PAUSE_MENU") == pm::kChannel, "PAUSE_MENU hashes to the channel the game uses");
    check(pm::name_hash("MODSDK_MODS") == 0xC16BD761, "the hash is the game's (MODSDK_MODS, as the game hashed it)");
    check(pm::name_hash("pause_menu") == pm::name_hash("PAUSE_MENU"), "the hash ignores case");
    check(pm::event_name(1, 2) == "VIMP_1_2", "event names");
}

void test_step() {
    pm::Entry e;
    e.kind = pm::Entry::Kind::Choice;
    e.choices = {"a", "b", "c"};
    check(pm::step(e, 2, +1) == 0 && pm::step(e, 0, -1) == 2, "a wrapping choice wraps both ways");
    check(pm::step(e, 1, +1) == 2 && pm::step(e, 1, -1) == 0, "a choice steps by one");
    e.wrap = false;
    check(pm::step(e, 2, +1) == 2 && pm::step(e, 0, -1) == 0, "a choice without wrap stops at the ends");
}

void test_decode() {
    std::vector<pm::Page> pages = sample_pages();
    uint32_t select[3] = {0xB841988C, 2, pm::name_hash("VIMP_0_1")};
    pm::Event e = pm::decode(pm::kChannel, select, pages);
    check(e.kind == pm::Event::Kind::Select && e.page == 0 && e.entry == 1, "a select event names its entry");
    uint32_t left[3] = {0xBB5C7348, 0xFFFFFFFF, pm::name_hash("VIMP_0_2")};
    e = pm::decode(pm::kChannel, left, pages);
    check(e.kind == pm::Event::Kind::Adjust && e.entry == 2 && e.direction == -1, "an adjust event gives its direction");
    uint32_t right[3] = {0xBB5C7348, 1, pm::name_hash("VIMP_0_0")};
    check(pm::decode(pm::kChannel, right, pages).direction == 1, "right is +1");
    check(pm::decode(0x7EE5DFB9, select, pages).kind == pm::Event::Kind::None, "another channel is not ours");
    uint32_t other[3] = {0xB841988C, 0, pm::name_hash("EXIT_TO_GAME")};
    check(pm::decode(pm::kChannel, other, pages).kind == pm::Event::Kind::None, "the game's own events are not ours");
    uint32_t missing[3] = {0xB841988C, 0, pm::name_hash("VIMP_5_0")};
    check(pm::decode(pm::kChannel, missing, pages).kind == pm::Event::Kind::None, "an entry we do not have is not ours");
}

void test_refusals() {
    std::vector<uint8_t> out;
    std::string error;
    const uint8_t not_rbf[] = {1, 2, 3, 4, 5, 6, 7, 8};
    check(!pm::build(not_rbf, sizeof(not_rbf), sample_pages(), out, &error) && out.empty(),
          "bytes that are no layout are refused");
    // A small layout of another screen: read, but not the pause menu.
    const uint8_t other[] = {'R', 'B', 'F', '0', 0xFB, 0xFF, 0x01, 0x00, 0, 0, 4, 0, 'R', 'o', 'o', 't', 0, 0, 0, 0, 0, 0, 0xFF, 0xFF};
    check(!pm::build(other, sizeof(other), sample_pages(), out, &error) && error.find("not the pause menu") != std::string::npos,
          "another screen is refused: " + error);
    std::vector<pm::Page> bad = sample_pages();
    bad[0].entries[0].choices = {"only one"};
    check(!pm::build(other, sizeof(other), bad, out, &error) && error.find("choices") != std::string::npos,
          "a choice with one label is refused");
    bad = sample_pages();
    bad[0].entries[2].index = 11;
    check(!pm::build(other, sizeof(other), bad, out, &error), "a choice starting past its labels is refused");
}

int count_named(const Node& n, std::string_view name) {
    int found = 0;
    if (n.kind == Node::Kind::Struct) {
        if (const Node* c = n.child("Name"); c != nullptr && c->text() == name) ++found;
        for (const Node& c : n.children) found += count_named(c, name);
    }
    return found;
}

int count_text(const Node& n, std::string_view element, std::string_view text) {
    int found = n.kind == Node::Kind::Struct && n.name == element && n.text() == text ? 1 : 0;
    for (const Node& c : n.children) found += count_text(c, element, text);
    return found;
}

void test_build_on_the_game() {
    const char* path = std::getenv("VIMP_SAMPLE_PAUSE_MENU");
    if (path == nullptr || *path == 0) {
        std::printf("SKIPPED test_build_on_the_game: VIMP_SAMPLE_PAUSE_MENU is not set\n");
        return;
    }
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> in((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    std::vector<uint8_t> out;
    std::string error;
    check(pm::build(in.data(), in.size(), sample_pages(), out, &error), "the pause menu builds: " + error);
    modsdk::rbf::Document doc;
    check(modsdk::rbf::parse(out.data(), out.size(), doc, &error), "the built menu reads back: " + error);
    Node& root = doc.root;

    Node* settings = modsdk::rbf::find_named(root, "PREFAB_List_Item_Settings");
    Node* list = settings ? modsdk::rbf::parent_of(root, settings) : nullptr;
    bool after = false;
    if (list != nullptr) {
        size_t i = static_cast<size_t>(settings - list->children.data());
        const Node* name = i + 1 < list->children.size() ? list->children[i + 1].child("Name") : nullptr;
        after = name != nullptr && name->text() == "PREFAB_List_Item_Vimp";
    }
    check(after, "the VI:MP entry comes right after Settings");
    check(count_text(root, "SubscreenLink", "SS_Vimp_Menu") == 1, "the VI:MP entry opens the VI:MP subscreen");
    check(count_named(root, "SS_Vimp_Menu") == 1 && count_named(root, "SS_Vimp_Page_0") == 1 &&
              count_named(root, "SS_Vimp_Page_1") == 1,
          "the VI:MP subscreen and one per page");
    check(count_named(root, "SS_SaveGame_Index_Open") == 1 && count_named(root, "PREFAB_List_Item_Save") == 1,
          "Game's subscreen is left as it was");
    check(count_text(root, "SubscreenLink", "SS_Vimp_Page_0") == 1 && count_text(root, "SubscreenLink", "SS_Vimp_Page_1") == 1,
          "each page has an entry in the VI:MP list");
    check(count_text(root, "RawText", "First mod") == 2 && count_text(root, "RawText", "Second mod") == 2,
          "each page's title is its entry's label and its header");
    check(count_text(root, "HashParameter", "VIMP_0_0") == 1 && count_text(root, "HashParameter", "VIMP_0_1") == 1 &&
              count_text(root, "HashParameter", "VIMP_0_2") == 1 && count_text(root, "HashParameter", "VIMP_1_0") == 1,
          "every entry sends its own event");
    check(count_named(root, "TXT_Value") == 2 && count_named(root, "STORE_Value") == 2, "the two choices show a value");
    check(count_text(root, "Item", "On") == 1 && count_text(root, "Item", "10") == 1, "the choices' labels are in");
    check(count_text(root, "Path", "@.SCRN_PauseMenu.Children.SS_Vimp_Menu.Children.SS_Vimp_Page_1.Visible") == 1,
          "a page hides the VI:MP list");
    check(count_text(root, "Path", "@.SCRN_PauseMenu.Children.SS_Vimp_Menu.Visible") == 1,
          "the VI:MP subscreen hides the main list");
    Node* mods = modsdk::rbf::find_named(root, "SS_Vimp_Menu");
    Node* page = modsdk::rbf::find_named(root, "SS_Vimp_Page_1");
    check(mods != nullptr && page != nullptr && modsdk::rbf::parent_of(root, page) == mods->child("Children"),
          "the pages are inside the VI:MP subscreen, so B goes back to it");
    Node* first = modsdk::rbf::find_named(root, "SS_Vimp_Page_0");
    Node* store = first ? modsdk::rbf::find_named(*first, "STORE_Value") : nullptr;
    int64_t alpha = -1;
    for (const Node& c : store ? store->children : std::vector<Node>{})
        if (c.kind == Node::Kind::Value && c.name == "Alpha" && c.data.size() == 8) memcpy(&alpha, c.data.data(), 8);
    check(alpha == 1, "a choice starts at its index (Enabled: On)");
    // The built menu is stable: building writes what reading it back writes.
    std::vector<uint8_t> again;
    check(modsdk::rbf::write(doc, again, &error) && again == out, "the built menu round-trips");
    // No pages: just the VI:MP entry and an empty VI:MP list.
    check(pm::build(in.data(), in.size(), {}, out, &error), "a menu with no pages builds: " + error);
}

// VI:MP: a small menu of our own with the names the builder looks for, so the build runs without the game's file.
Node small_item(const char* name) {
    using namespace modsdk::rbf;
    return make_typed("Item", "Prefab",
                      {element("Name", name),
                       make("BehaviorSet", {make("Behaviors", {make("Item", {element("Name", "focusable")}),
                                                              make("Item", {element("Name", "selectable"),
                                                                            make("FlowOp", {element("Op", "GO")})})})}),
                       make("Children", {make("Item", {element("Name", "IMG_Icon"), element("Texture", "gear")}),
                                         make("Item", {element("Name", "IMG_Icon_Focused"), element("Texture", "gear_focus")}),
                                         make("Item", {element("Name", "TXT_Label"), element("Text", "KEY")})})});
}

std::vector<uint8_t> small_menu() {
    using namespace modsdk::rbf;
    Node hidden = make("Item", {make("BindingSetup", {element("Path", "@.SCRN_PauseMenu.Children.SS_SaveGame_Index_Open.Visible")})});
    Node main = make("Item", {element("Name", "MAIN"), make("BindingSet", {make("LinkRequests", {hidden})}),
                              make("Children", {small_item("PREFAB_List_Item_Settings"), small_item("PREFAB_List_Item_Last")})});
    Node list = make("Item", {element("Name", "STACK_Navigation_SaveGame_Index"),
                              make("Children", {small_item("PREFAB_List_Item_Save"), small_item("PREFAB_List_Item_Load"),
                                                small_item("PREFAB_List_Item_New"), small_item("PREFAB_List_Item_Exit")})});
    Node options = make("Item", {element("Name", "PREFAB_Options_SaveGame_Index"),
                                 make("Children", {make("Item", {element("Name", "TXT_Header"), element("Text", "KEY")}), list})});
    Node game = make("Item", {element("Name", "SS_SaveGame_Index_Open"), make("Children", {options})});
    Document doc;
    doc.wide = true;
    doc.root = make("Root", {make("Item", {element("Name", "SCRN_PauseMenu"), make("Children", {main, game})})});
    std::vector<uint8_t> bytes;
    std::string error;
    check(write(doc, bytes, &error), "the small menu writes: " + error);
    return bytes;
}

// VI:MP: pages whose entry is in the main list itself (Disconnect, Quit).
void test_main_pages() {
    using modsdk::rbf::find_named;
    using modsdk::rbf::parent_of;
    const std::vector<uint8_t> in = small_menu();
    pm::Entry yes;
    yes.label = "Yes";
    std::vector<pm::Page> pages = sample_pages();
    pages.push_back(pm::Page{"Disconnect", {yes}, true, "index_leave"});
    pages.push_back(pm::Page{"Quit", {yes}, true});
    std::vector<uint8_t> out;
    std::string error;
    check(pm::build(in.data(), in.size(), pages, out, &error), "a menu with main pages builds: " + error);
    modsdk::rbf::Document doc;
    check(modsdk::rbf::parse(out.data(), out.size(), doc, &error), "and reads back: " + error);
    Node& root = doc.root;
    std::string order;
    if (Node* settings = find_named(root, "PREFAB_List_Item_Settings"))
        for (const Node& c : parent_of(root, settings)->children)
            if (const Node* name = c.child("Name")) order += name->text().substr(17) + " ";
    check(order == "Settings Vimp Vimp_Main_2 Vimp_Main_3 Last ", "the main list, in order: " + order);
    Node* game = find_named(root, "SS_SaveGame_Index_Open");
    Node* beside = game ? parent_of(root, game) : nullptr;
    for (const char* name : {"SS_Vimp_Menu", "SS_Vimp_Page_2", "SS_Vimp_Page_3"}) {
        Node* sub = find_named(root, name);
        check(sub && beside && parent_of(root, sub) == beside, std::string(name) + " is a subscreen of the main list");
    }
    Node* mods = find_named(root, "SS_Vimp_Menu");
    check(mods && find_named(*mods, "SS_Vimp_Page_1") && !find_named(*mods, "SS_Vimp_Page_2") &&
              count_text(*mods, "RawText", "Disconnect") == 0,
          "the VI:MP list has only its own pages");
    for (const char* p : {"2", "3"}) {
        const std::string n = p;
        check(count_text(root, "SubscreenLink", "SS_Vimp_Page_" + n) == 1, "one entry opens page " + n);
        check(count_text(root, "HashParameter", "VIMP_" + n + "_0") == 1, "page " + n + " sends its event");
        check(count_text(root, "Path", "@.SCRN_PauseMenu.Children.SS_Vimp_Page_" + n + ".Visible") == 1,
              "page " + n + " hides the main list");
    }
    Node* leave = find_named(root, "PREFAB_List_Item_Vimp_Main_2");
    Node* quit = find_named(root, "PREFAB_List_Item_Vimp_Main_3");
    check(leave && count_text(*leave, "Texture", "index_leave") == 1 && count_text(*leave, "Texture", "index_leave_focus") == 1 &&
              count_text(root, "Texture", "index_leave") == 1,
          "a main page's own icon, on its entry only");
    check(quit && count_text(*quit, "Texture", "gear") == 1, "with none it keeps the Settings one");
    check(count_text(root, "Op", "GO") == 6, "only the game's own entries keep their flow");
    uint32_t select[3] = {0xB841988C, 0, pm::name_hash("VIMP_3_0")};
    pm::Event e = pm::decode(pm::kChannel, select, pages);
    check(e.kind == pm::Event::Kind::Select && e.page == 3 && e.entry == 0, "a main page's event names it");

    // Only main pages: no VI:MP entry, nor the list behind it.
    pages.erase(pages.begin(), pages.begin() + 2);
    check(pm::build(in.data(), in.size(), pages, out, &error), "a menu with only main pages builds: " + error);
    check(modsdk::rbf::parse(out.data(), out.size(), doc, &error), "and reads back: " + error);
    order.clear();
    if (Node* settings = find_named(doc.root, "PREFAB_List_Item_Settings"))
        for (const Node& c : parent_of(doc.root, settings)->children)
            if (const Node* name = c.child("Name")) order += name->text().substr(17) + " ";
    check(order == "Settings Vimp_Main_0 Vimp_Main_1 Last ", "only they are added: " + order);
    check(!find_named(doc.root, "SS_Vimp_Menu") && find_named(doc.root, "SS_Vimp_Page_0") &&
              find_named(doc.root, "SS_Vimp_Page_1") && count_text(doc.root, "RawText", "VI:MP") == 0 &&
              count_text(doc.root, "Path", "@.SCRN_PauseMenu.Children.SS_Vimp_Menu.Visible") == 0,
          "nothing of the VI:MP list is left");
}

}  // namespace

int main() {
    test_names();
    test_step();
    test_decode();
    test_refusals();
    test_main_pages();
    test_build_on_the_game();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
