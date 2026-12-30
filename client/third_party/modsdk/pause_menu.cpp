// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, core/pause_menu.cpp), MIT, Copyright (c) 2026
// The modsdk authors (LICENSE here). VI:MP: the entry is "VI:MP" instead of "Mods", its names and events are
// SS_Vimp_* / PREFAB_List_Item_Vimp* / VIMP_<page>_<entry> (so they never meet modsdk's own), and C++17; each change
// is marked "VI:MP:".
#include "pause_menu.h"

#include <algorithm>
#include <cctype>
#include <functional>

#include "rbf.h"

namespace modsdk::pause_menu {

namespace {

using rbf::element;
using rbf::make;
using rbf::make_typed;
using rbf::Node;

// Names in the game's layout (build 1.0.2.1).
constexpr const char* kSettingsEntry = "PREFAB_List_Item_Settings";
constexpr const char* kGameSubscreen = "SS_SaveGame_Index_Open";
constexpr const char* kGameOptions = "PREFAB_Options_SaveGame_Index";
constexpr const char* kGameList = "STACK_Navigation_SaveGame_Index";
constexpr const char* kGameItems[] = {"PREFAB_List_Item_Save", "PREFAB_List_Item_Load", "PREFAB_List_Item_New",
                                      "PREFAB_List_Item_Exit"};
constexpr const char* kMainHidden = "@.SCRN_PauseMenu.Children.SS_SaveGame_Index_Open.Visible";
constexpr const char* kModsSubscreen = "SS_Vimp_Menu";  // VI:MP: was SS_Modsdk_Mods
constexpr const char* kScreen = "@.SCRN_PauseMenu.Children.";
constexpr const char* kMenuTitle = "VI:MP";  // VI:MP: the entry and its list's header (was "Mods")
constexpr uint32_t kSelectKind = 0xB841988C;  // a ScriptEventOp's event
constexpr uint32_t kAdjustKind = 0xBB5C7348;  // an adjustable behaviour's step

bool fail(std::string* error, std::string why) {
    if (error != nullptr) *error = std::move(why);
    return false;
}

Node* find_if(Node& root, const std::function<bool(const Node&)>& pred) {
    if (root.kind != Node::Kind::Struct) return nullptr;
    if (pred(root)) return &root;
    for (Node& c : root.children)
        if (Node* found = find_if(c, pred)) return found;
    return nullptr;
}

void remove_children(Node& node, std::string_view name) {
    // VI:MP: C++17 (std::erase_if is C++20).
    node.children.erase(std::remove_if(node.children.begin(), node.children.end(),
                                       [&](const Node& c) { return c.kind == Node::Kind::Struct && c.name == name; }),
                        node.children.end());
}

size_t index_in(const Node& parent, const Node* child) { return static_cast<size_t>(child - parent.children.data()); }

void insert_after(Node& parent, const Node* sibling, Node node) {
    parent.children.insert(parent.children.begin() + static_cast<std::ptrdiff_t>(index_in(parent, sibling)) + 1,
                           std::move(node));
}

// An element's text payload becomes literal text: <Text>KEY</Text> to <RawText>text</RawText>.
bool set_literal(Node& owner, std::string_view text) {
    Node* t = owner.child("Text");
    if (t == nullptr) t = owner.child("RawText");
    if (t == nullptr) return false;
    t->name = "RawText";
    t->set_text(text);
    return true;
}

Node script_event(std::string_view event) {
    return make("ScriptEventOp", {element("EventChannel", "PAUSE_MENU"), element("HashParameter", event)});
}

Node link(std::string_view member, std::string_view source, bool two_way) {
    std::vector<Node> setup{element("PathType", "PATH_LOCAL"), element("Path", source)};
    if (two_way) setup.push_back(make("Relationship", {element("connectionMode", "BIND_TWO_WAY")}));
    return make("Item", {make("MemberPath", {element("PathType", "PATH_LOCAL"), element("Path", member)}),
                         make("BindingSetup", std::move(setup))});
}

// The node's <BindingSet><LinkRequests>, added when it has none.
Node& link_requests(Node& node) {
    Node* set = node.child("BindingSet");
    if (set == nullptr) {
        Node* behaviors = node.child("BehaviorSet");
        Node fresh = make("BindingSet", {make("LinkRequests", {})});
        if (behaviors != nullptr) {
            insert_after(node, behaviors, std::move(fresh));
        } else {
            node.children.push_back(std::move(fresh));
        }
        set = node.child("BindingSet");
    }
    Node* requests = set->child("LinkRequests");
    if (requests == nullptr) {
        set->children.push_back(make("LinkRequests", {}));
        requests = set->child("LinkRequests");
    }
    return *requests;
}

Node hidden_store(std::string_view name, int64_t alpha) {
    return make_typed("Item", "UIRectangle",
                      {make("LayoutParams", {rbf::value_double("width", 1.0), rbf::value_double("height", 1.0),
                                             element("widthContentMode", "CONTENT_MODE_RAW"),
                                             element("heightContentMode", "CONTENT_MODE_RAW"),
                                             element("horizontalAlignment", "HALIGN_LEFT"),
                                             element("verticalAlignment", "VALIGN_TOP")}),
                       element("Name", name), rbf::value_int("Alpha", alpha), rbf::value_bool("Visible", false)});
}

Node value_text(const std::vector<std::string>& labels) {
    std::vector<Node> dictionary;
    for (size_t i = 0; i < labels.size(); ++i) {
        Node entry = make("Item", {rbf::value_int("key", static_cast<int64_t>(i))});
        entry.set_text(labels[i]);
        dictionary.push_back(std::move(entry));
    }
    Node binding = link("RawText", "^.^.^.^.BehaviorSet.Behaviors.dataContext.Value", false);
    binding.children.push_back(make_typed("Converter", "rage__fwuiIntConstStringDictionaryConversion",
                                          {make("Dictionary", std::move(dictionary))}));
    return make_typed(
        "Item", "UIText",
        {make("LayoutParams", {rbf::value_double("rightMargin", 48.0), element("widthContentMode", "CONTENT_MODE_AUTO"),
                               element("heightContentMode", "CONTENT_MODE_AUTO"),
                               element("horizontalAlignment", "HALIGN_RIGHT"),
                               element("verticalAlignment", "VALIGN_CENTER")}),
         make("BindingSet", {make("LinkRequests", {std::move(binding)})}),
         make_typed("DependencyLayoutParams", "rage__GridChildParams", {rbf::value_int("column", 2)}),
         element("Style", "MENU_TEXT_NEUTRAL_ENABLED"), element("Name", "TXT_Value")});
}

// A list entry made from a template entry of the game's: its name and label
// changed and its FlowOp removed, so that selecting it does nothing yet.
bool entry_from(const Node& tmpl, std::string_view name, std::string_view label, Node& out, Node*& selectable,
                std::string* error) {
    out = tmpl;
    out.child("Name")->set_text(name);
    Node* text = rbf::find_named(out, "TXT_Label");
    selectable = rbf::find_named(out, "selectable");
    if (text == nullptr || !set_literal(*text, label) || selectable == nullptr)
        return fail(error, "a list entry of the game's has no label or no selectable behaviour");
    remove_children(*selectable, "FlowOp");
    return true;
}

// VI:MP: the two images of a main entry's icon.
bool set_icon(Node& entry, const std::string& icon) {
    Node* plain = rbf::find_named(entry, "IMG_Icon");
    Node* focused = rbf::find_named(entry, "IMG_Icon_Focused");
    if (plain == nullptr || focused == nullptr || plain->child("Texture") == nullptr ||
        focused->child("Texture") == nullptr)
        return false;
    plain->child("Texture")->set_text(icon);
    focused->child("Texture")->set_text(icon + "_focus");
    return true;
}

bool page_entry(const Node& tmpl, size_t page, size_t n, const Entry& entry, Node& out, std::string* error) {
    Node* selectable = nullptr;
    if (!entry_from(tmpl, "PREFAB_List_Item_Vimp_" + std::to_string(n), entry.label, out, selectable, error))
        return false;
    std::string event = event_name(page, n);
    if (entry.kind == Entry::Kind::Action) {
        remove_children(*selectable, "ScriptEventOp");
        selectable->children.push_back(script_event(event));
        return true;
    }
    Node* behaviors = out.child("BehaviorSet") ? out.child("BehaviorSet")->child("Behaviors") : nullptr;
    Node* focusable = behaviors ? rbf::find_named(*behaviors, "focusable") : nullptr;
    Node* children = out.child("Children");
    Node* label = rbf::find_named(out, "TXT_Label");
    Node* row = label ? rbf::parent_of(out, label) : nullptr;
    if (focusable == nullptr || children == nullptr || row == nullptr)
        return fail(error, "a list entry of the game's is not built as expected");
    auto last = static_cast<double>(entry.choices.size() - 1);
    insert_after(*behaviors, focusable,
                 make_typed("Item", "uiScreenInputDoubleRangedDataAdjustableBehavior",
                            {element("Name", "dataContext"), script_event(event), element("HintText", "IB_ADJUST"),
                             rbf::value_double("Min", 0.0), rbf::value_double("Max", last),
                             rbf::value_bool("Wrap", entry.wrap)}));
    Node& requests = link_requests(out);
    requests.children.push_back(link("BehaviorSet.Behaviors.dataContext.Value", "Children.STORE_Value.Alpha", true));
    requests.children.push_back(link("BehaviorSet.Behaviors.dataContext.Step", "Children.STORE_Step.Alpha", false));
    children = out.child("Children");
    children->children.insert(children->children.begin(), hidden_store("STORE_Step", 1));
    children->children.insert(children->children.begin(), hidden_store("STORE_Value", entry.index));
    label = rbf::find_named(out, "TXT_Label");
    row = rbf::parent_of(out, label);
    insert_after(*row, label, value_text(entry.choices));
    return true;
}

// A subscreen made from Game's: renamed, with `header` and `entries` as its list.
bool subscreen_from(const Node& tmpl, std::string_view name, std::string_view header, std::vector<Node> entries,
                    Node& out, std::string* error) {
    out = tmpl;
    out.child("Name")->set_text(name);
    Node* options = rbf::find_named(out, kGameOptions);
    Node* list = rbf::find_named(out, kGameList);
    Node* title = rbf::find_named(out, "TXT_Header");
    if (options == nullptr || list == nullptr || title == nullptr || !set_literal(*title, header))
        return fail(error, "Game's subscreen is not built as expected");
    options->child("Name")->set_text("PREFAB_Options_" + std::string(name));
    list->child("Name")->set_text("STACK_Navigation_" + std::string(name));
    Node* children = list->child("Children");
    if (children == nullptr) return fail(error, "Game's list has no entries");
    size_t at = children->children.size();
    for (const char* game : kGameItems) {
        Node* item = rbf::find_named(*children, game);
        if (item == nullptr) return fail(error, std::string("Game's list has no ") + game);
        at = std::min(at, index_in(*children, item));
        children->children.erase(children->children.begin() + static_cast<std::ptrdiff_t>(index_in(*children, item)));
    }
    children->children.insert(children->children.begin() + static_cast<std::ptrdiff_t>(at),
                              std::make_move_iterator(entries.begin()), std::make_move_iterator(entries.end()));
    return true;
}

std::string page_subscreen(size_t page) { return "SS_Vimp_Page_" + std::to_string(page); }

// The path of a page's Visible, inside the Mods subscreen.
std::string page_path(size_t page) {
    return std::string(kScreen) + kModsSubscreen + ".Children." + page_subscreen(page) + ".Visible";
}

}  // namespace

uint32_t name_hash(std::string_view name) {
    uint32_t h = 0;
    for (char c : name) {
        h += static_cast<uint8_t>(std::tolower(static_cast<unsigned char>(c)));
        h += h << 10;
        h ^= h >> 6;
    }
    h += h << 3;
    h ^= h >> 11;
    h += h << 15;
    return h;
}

std::string event_name(size_t page, size_t entry) {
    return "VIMP_" + std::to_string(page) + "_" + std::to_string(entry);
}

bool build(const uint8_t* original, size_t size, const std::vector<Page>& pages, std::vector<uint8_t>& out,
           std::string* error) {
    out.clear();
    for (const Page& page : pages) {
        for (const Entry& entry : page.entries) {
            if (entry.kind != Entry::Kind::Choice) continue;
            if (entry.choices.size() < 2 || entry.choices.size() > kMostChoices)
                return fail(error, "\"" + entry.label + "\" needs 2 to " + std::to_string(kMostChoices) + " choices");
            if (entry.index < 0 || static_cast<size_t>(entry.index) >= entry.choices.size())
                return fail(error, "\"" + entry.label + "\" starts at a choice it does not have");
        }
    }
    rbf::Document doc;
    std::string why;
    if (!rbf::parse(original, size, doc, &why)) return fail(error, "the pause menu does not read: " + why);
    if (!doc.wide) return fail(error, "the pause menu is not GTA VI's (no wide marker)");
    Node& root = doc.root;
    Node* settings = rbf::find_named(root, kSettingsEntry);
    Node* game = rbf::find_named(root, kGameSubscreen);
    Node* main_hidden = find_if(root, [](const Node& n) {
        const Node* setup = n.name == "Item" ? n.child("BindingSetup") : nullptr;
        const Node* path = setup ? setup->child("Path") : nullptr;
        return path != nullptr && path->text() == kMainHidden;
    });
    if (settings == nullptr || game == nullptr || main_hidden == nullptr)
        return fail(error, "this is not the pause menu we know (build 1.0.2.1)");
    Node* game_list = rbf::find_named(*game, kGameList);
    Node* entry_template = game_list ? rbf::find_named(*game_list, kGameItems[0]) : nullptr;
    if (entry_template == nullptr) return fail(error, "Game's subscreen has no Save entry");
    const Node game_template = *game;
    const Node item_template = *entry_template;
    const Node hidden_template = *main_hidden;

    // The Mods subscreen, with one subscreen per page inside it. The game keeps
    // open subscreens as the layout nests them: a page that sits next to Mods
    // replaces it, and B from there goes back to the main list.
    std::vector<Node> page_links;
    for (size_t p = 0; p < pages.size(); ++p) {
        if (pages[p].main) continue;  // VI:MP: in the main list, below
        Node link_entry;
        Node* selectable = nullptr;
        if (!entry_from(item_template, "PREFAB_List_Item_Vimp_" + std::to_string(p), pages[p].title, link_entry,
                        selectable, error))
            return false;
        selectable->children.push_back(element("SubscreenLink", page_subscreen(p)));
        page_links.push_back(std::move(link_entry));
    }
    Node mods;
    if (!subscreen_from(game_template, kModsSubscreen, kMenuTitle, std::move(page_links), mods, error)) return false;
    // The Mods list hides while a page is open.
    Node* mods_options = rbf::find_named(mods, "PREFAB_Options_" + std::string(kModsSubscreen));
    if (mods_options == nullptr) return fail(error, "the Mods subscreen has no options grid");
    for (size_t p = 0; p < pages.size(); ++p) {
        if (pages[p].main) continue;  // VI:MP
        Node hide = hidden_template;
        hide.child("BindingSetup")->child("Path")->set_text(page_path(p));
        link_requests(*mods_options).children.push_back(std::move(hide));
    }
    Node* mods_children = mods.child("Children");
    if (mods_children == nullptr) return fail(error, "Game's subscreen has no children");
    std::vector<Node> main_pages;  // VI:MP: the pages the main list opens itself
    for (size_t p = 0; p < pages.size(); ++p) {
        std::vector<Node> entries;
        for (size_t e = 0; e < pages[p].entries.size(); ++e) {
            Node entry;
            if (!page_entry(item_template, p, e, pages[p].entries[e], entry, error)) return false;
            entries.push_back(std::move(entry));
        }
        Node page;
        if (!subscreen_from(game_template, page_subscreen(p), pages[p].title, std::move(entries), page, error))
            return false;
        (pages[p].main ? main_pages : mods_children->children).push_back(std::move(page));  // VI:MP
    }

    // The main list hides while Mods is open (and so while a page in it is).
    // VI:MP: with only main pages there is no VI:MP entry, and no list behind it.
    const bool list = pages.empty() || std::any_of(pages.begin(), pages.end(), [](const Page& p) { return !p.main; });
    Node* main_hides = rbf::parent_of(root, main_hidden);
    if (list) {
        Node hide = hidden_template;
        hide.child("BindingSetup")->child("Path")->set_text(std::string(kScreen) + kModsSubscreen + ".Visible");
        main_hides->children.push_back(std::move(hide));
    }
    // VI:MP: and while one of the main list's own pages is.
    for (size_t p = 0; p < pages.size(); ++p) {
        if (!pages[p].main) continue;
        Node page_hide = hidden_template;
        page_hide.child("BindingSetup")->child("Path")->set_text(std::string(kScreen) + page_subscreen(p) + ".Visible");
        main_hides->children.push_back(std::move(page_hide));
    }
    // Pointers into the tree are stale after the insert above: find them again.
    game = rbf::find_named(root, kGameSubscreen);
    if (list) insert_after(*rbf::parent_of(root, game), game, std::move(mods));
    for (Node& page : main_pages) {  // VI:MP: beside it, so B goes back to the main list
        game = rbf::find_named(root, kGameSubscreen);
        insert_after(*rbf::parent_of(root, game), game, std::move(page));
    }

    // The Mods entry, after Settings.
    settings = rbf::find_named(root, kSettingsEntry);
    Node mods_entry;
    Node* selectable = nullptr;
    if (!entry_from(*settings, "PREFAB_List_Item_Vimp", kMenuTitle, mods_entry, selectable, error)) return false;
    selectable->children.push_back(element("SubscreenLink", kModsSubscreen));
    if (list) insert_after(*rbf::parent_of(root, settings), settings, std::move(mods_entry));
    // VI:MP: then the main list's own pages, in order.
    std::string before = list ? "PREFAB_List_Item_Vimp" : kSettingsEntry;
    for (size_t p = 0; p < pages.size(); ++p) {
        if (!pages[p].main) continue;
        settings = rbf::find_named(root, kSettingsEntry);
        const std::string name = "PREFAB_List_Item_Vimp_Main_" + std::to_string(p);
        Node entry;
        if (!entry_from(*settings, name, pages[p].title, entry, selectable, error)) return false;
        if (!pages[p].icon.empty() && !set_icon(entry, pages[p].icon))
            return fail(error, "the Settings entry has no icon where expected");
        selectable->children.push_back(element("SubscreenLink", page_subscreen(p)));
        Node* last = rbf::find_named(root, before);
        insert_after(*rbf::parent_of(root, last), last, std::move(entry));
        before = name;
    }

    if (!rbf::write(doc, out, &why)) return fail(error, "the built menu does not write: " + why);
    return true;
}

Event decode(uint32_t channel, const uint32_t payload[3], const std::vector<Page>& pages) {
    Event event;
    if (channel != kChannel || payload == nullptr) return event;
    if (payload[0] != kSelectKind && payload[0] != kAdjustKind) return event;
    for (size_t p = 0; p < pages.size(); ++p) {
        for (size_t e = 0; e < pages[p].entries.size(); ++e) {
            if (name_hash(event_name(p, e)) != payload[2]) continue;
            event.page = p;
            event.entry = e;
            if (payload[0] == kSelectKind) {
                event.kind = Event::Kind::Select;
            } else {
                event.kind = Event::Kind::Adjust;
                event.direction = static_cast<int32_t>(payload[1]) < 0 ? -1 : 1;
            }
            return event;
        }
    }
    return event;
}

int step(const Entry& entry, int index, int direction) {
    auto n = static_cast<int>(entry.choices.size());
    if (n == 0) return 0;
    int next = index + (direction < 0 ? -1 : 1);
    if (entry.wrap) return ((next % n) + n) % n;
    return std::clamp(next, 0, n - 1);
}

}  // namespace modsdk::pause_menu
