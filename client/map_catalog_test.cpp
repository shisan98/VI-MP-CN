// Pure registry and navigation tests, independent of the game UI and the script host.
#include "map_catalog.h"
#include "mapper.h"

#include <cstdio>
#include <cstdlib>
#include <initializer_list>

namespace {
using namespace map_categories;
const int first = 1, second = 2;
constexpr Owner a = &first, b = &second;

void check(bool ok, const char* message) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", message);
        std::exit(1);
    }
}

void expect(Catalog& data, Request r, std::string_view expected = {}) {
    auto label = [](std::string_view text) -> uint32_t { return text.empty() ? 0u : text.front(); };
    const char* error = data.edit(r, label);
    check(error ? expected == error : expected.empty(), error ? error : "request should have failed");
}

bool rows(const std::vector<Item>& items, std::initializer_list<Row> expected) {
    return std::equal(items.begin(), items.end(), expected.begin(), expected.end(),
                      [](const Item& item, Row row) {
                          return item.row.kind == row.kind && item.row.value == row.value;
                      });
}

void stockMasks() {
    Catalog data;
    check(stock("story") == 0x4A49FFAF && stock("unknown") == 0, "native title lookup");
    expect(data, {Action::Tab, a, "activities", {}, "Activities"}, "invalid_id");
    expect(data, {Action::Visibility, a, "unknown"}, "unknown_category");
    auto hide = [&](Owner owner, std::string_view name, bool value = true) {
        expect(data, {Action::Visibility, owner, name, {}, {}, 0, 0, !value});
    };
    hide(a, "food");
    hide(a, "story");
    hide(a, "personal");
    hide(a, "story");
    hide(b, "story");
    check(data.hidden.at(a) == std::set<uint32_t>{stock("personal"), stock("story"), stock("food")},
          "hide first, middle and last without duplicates");
    hide(a, "story", false);
    check(!data.hidden.at(a).contains(stock("story")) && data.hidden.at(b).contains(stock("story")),
          "one resource cannot unhide another's mask");
    data.release(a);
    check(data.hidden.size() == 1 && data.hidden.contains(b), "release only the owner's mask");
    hide(b, "story", false);
    check(data.hidden.empty(), "last mask removed");
}

void tabPictures() {
    using map_heap::resolveTabPicture;
    const std::pair<uint32_t, const char*> icons[] = {
        {0xA273BAB9, "filter_personal"}, {0x0968CE4A, "filter_story"},
        {0xEF408E04, "filter_opportunities"}, {0xD8EFC63C, "filter_activities"},
        {0x429DEDB6, "filter_vehicles"}, {0xBBC532C0, "filter_weapons"},
        {0xEC66FD5B, "filter_shop_clothing"}, {0xBA160184, "filter_shop_food"},
    };
    for (auto [icon, name] : icons) {
        const auto full = mapper::name64(name);
        check(static_cast<uint32_t>(full) == icon && resolveTabPicture(icon, {}) == full, name);
    }

    const std::vector<uint64_t> freeroam = {
        mapper::name64("filter_personal"), mapper::name64("filter_story"),
        mapper::name64("filter_activities"), mapper::name64("filter_vehicles")
    };
    Catalog data;
    expect(data, {Action::Tab, a, "finance", {}, "Finance", 0xEF408E04u});
    expect(data, {Action::Visibility, a, "robberies", {}, {}, 0, 0, false});
    const auto& tab = data.nodes.at(data.find(a, "finance"));
    check(resolveTabPicture(tab.icon, freeroam) == mapper::name64("filter_opportunities"),
          "money bag without a robberies row");
    expect(data, {Action::Icon, a, "finance", {}, {}, 0xBA160184u});
    check(resolveTabPicture(tab.icon, freeroam) == mapper::name64("filter_shop_food"), "change absent icon");
    expect(data, {Action::Icon, a, "finance"});
    check(resolveTabPicture(tab.icon, {}) == mapper::name64("filter_story"), "book without a story row");
    check(resolveTabPicture(0xEF408E04u, {0x12345678EF408E04ull}) == 0x12345678EF408E04ull,
          "prefer the complete key supplied by the game");
    check(resolveTabPicture(0x12345678EF408E04ull, freeroam) == 0x12345678EF408E04ull, "full key intact");
    check(resolveTabPicture(123, freeroam) == 123, "unknown short key unchanged");
    const auto scanner = mapper::name64("app_icon_police_scanner");
    check(scanner == 0x9F9F2856EB95939Eull, "police scanner UI key");
    expect(data, {Action::Tab, a, "police", {}, "Police", scanner});
    const auto& police = data.nodes.at(data.find(a, "police"));
    check(resolveTabPicture(police.icon, freeroam) == scanner, "full key in new tab");
    expect(data, {Action::Icon, a, "finance", {}, {}, scanner});
    check(tab.icon == scanner, "full key on replacement");
}

void tabColors() {
    Catalog data;
    expect(data, {Action::Tab, a, "city", {}, "City"});
    expect(data, {Action::Group, a, "clubs", "city", "Clubs"});
    const auto tab = data.find(a, "city");
    const auto& node = data.nodes.at(tab);
    for (auto action : {Action::IconColor, Action::HighlightColor}) {
        expect(data, {action, a, "clubs"}, "not_tab");
        expect(data, {action, a, "story"}, "unknown_category");
        expect(data, {action, b, "city"}, "unknown_category");
    }
    check(node.iconColor == kDefaultColor && node.highlightColor == kDefaultColor, "native tab colors");
    Request icon{Action::IconColor, a, "city"}, highlight{Action::HighlightColor, a, "city"};
    icon.iconColor = 0;
    highlight.highlightColor = 0xFFFFFFu;
    expect(data, icon);
    expect(data, highlight);
    check(node.iconColor == 0 && node.highlightColor == 0xFFFFFFu && !node.marked, "black and white");
    const Catalog snapshot = data;
    icon.iconColor = 0x1000000u;
    expect(data, icon, "invalid_color");
    check(node.iconColor == 0, "invalid RGB leaves previous color intact");
    expect(data, {Action::IconColor, a, "city"});
    check(node.iconColor == kDefaultColor && node.highlightColor == 0xFFFFFFu, "reset icon only");
    expect(data, {Action::HighlightColor, a, "city"});
    check(node.highlightColor == kDefaultColor && snapshot.nodes.at(tab).iconColor == 0 &&
          snapshot.nodes.at(tab).highlightColor == 0xFFFFFFu, "reset keeps open map colors");
}

void navigation() {
    Catalog data;
    expect(data, {Action::Tab, nullptr, "city", {}, "City"}, "invalid_owner");
    expect(data, {Action::Tab, a, "city", {}, "City", 123});
    expect(data, {Action::Tab, a, "city", {}, "City"}, "duplicate_id");
    expect(data, {Action::Tab, b, "city", {}, "Other"});
    const auto tab = data.find(a, "city"), other = data.find(b, "city");
    check(tab && other && tab != other && data.nodes.at(tab).icon == 123, "resource-scoped tab IDs");
    expect(data, {Action::Heading, a, {}, "city", "Empty"});
    expect(data, {Action::Heading, a, {}, "city", "Nightlife"});
    expect(data, {Action::Group, a, "clubs", "city", "Clubs"});
    expect(data, {Action::Group, a, "vip", "clubs", "VIP"}, "group_depth");
    expect(data, {Action::Heading, a, {}, "clubs", "Open"});
    const auto clubs = data.find(a, "clubs");
    Catalog old = data;
    expect(data, {Action::Icon, a, "clubs", {}, {}, 1}, "not_tab");
    expect(data, {Action::Icon, a, "story", {}, {}, 1}, "unknown_category");
    expect(data, {Action::Icon, a, "city", {}, {}, 0xEF408E04u});
    expect(data, {Action::Highlight, a, "city", {}, {}, 0, 0, true, true});
    check(data.nodes.at(tab).marked && data.nodes.at(tab).icon == 0xEF408E04u, "mark and change tab icon");
    check(!old.nodes.at(tab).marked && old.nodes.at(tab).icon == 123 &&
          !data.nodes.at(other).marked && data.nodes.at(other).icon == kDefaultTabIcon, "owner and snapshot");
    expect(data, {Action::Icon, a, "city"});
    expect(data, {Action::Highlight, a, "city"});
    check(!data.nodes.at(tab).marked && data.nodes.at(tab).icon == kDefaultTabIcon, "reset tab presentation");
    check(data.list(tab).empty(), "empty sections and groups suppressed");
    expect(data, {Action::Assign, b, {}, "clubs", {}, 0, 10}, "unknown_parent");
    expect(data, {Action::Remove, b, "clubs"}, "unknown_category");
    for (int id : {10, 11, 10}) expect(data, {Action::Assign, a, {}, "clubs", {}, 0, id});
    expect(data, {Action::Heading, a, {}, "city", "Music"});
    expect(data, {Action::Assign, a, {}, "city", {}, 0, 12});
    expect(data, {Action::Heading, a, {}, "city", "Trailing"});
    Navigation nav;
    nav.open(data, tab);
    check(rows(nav.items, {{Kind::Section,'N'}, {Kind::Group,'C'}, {Kind::Section,'M'}, {Kind::Marker,12}}),
          "keep insertion order and suppress unused headings");
    check(nav.focus == 1 && nav.child() == clubs && !nav.inside, "start at first target");
    nav.move(2);
    check(nav.focus == 3 && !nav.enter(data), "skip section forward, cannot enter a marker");
    nav.move(2);
    check(nav.focus == 1 && nav.enter(data) && nav.current() == clubs, "skip backward, enter group");
    check(rows(nav.items, {{Kind::Heading,'C'}, {Kind::Section,'O'}, {Kind::Marker,10}, {Kind::Marker,11}}),
          "group heading and deduplicated markers");
    check(nav.focus == 2 && !nav.enter(data), "skip both group headers");
    nav.move(1);
    nav.move(999);
    check(nav.focus == 3, "wrap past leading headings, ignore invalid focus");
    check(nav.back(data) && nav.focus == 1 && nav.current() == tab && !nav.back(data), "restore focus");

    const Catalog snapshot = data;
    expect(data, {Action::Visibility, a, "clubs", {}, {}, 0, 0, false});
    check(rows(data.list(tab), {{Kind::Section,'M'}, {Kind::Marker,12}}), "hide group and orphan section");
    expect(data, {Action::Visibility, a, "clubs"});
    expect(data, {Action::Visibility, a, "city", {}, {}, 0, 0, false});
    check(data.list(tab).empty() && snapshot.list(tab).size() == 4, "hide tab on next opening");
    expect(data, {Action::Visibility, a, "city"});
    expect(data, {Action::Assign, a, {}, "city", {}, 0, 10});
    check(rows(data.list(clubs), {{Kind::Heading,'C'}, {Kind::Section,'O'}, {Kind::Marker,11}}),
          "move a blip out of its group");
    expect(data, {Action::Assign, a, {}, {}, {}, 0, 10});
    data.forget(b, 11);
    check(data.list(clubs).size() == 3 && data.list(tab).size() == 4, "unassign and isolate forget");
    data.forget(a, 11);
    check(data.list(tab).size() == 2, "last blip removed hides group");
    expect(data, {Action::Remove, a, "clubs"});
    expect(data, {Action::Group, a, "clubs", "city", "Clubs"});
    expect(data, {Action::Remove, a, "city"});
    check(!data.find(a, "clubs") && data.find(b, "city") == other, "remove descendants only");
    data.release(b);
    check(data.nodes.empty() && snapshot.list(clubs).size() == 4, "release preserves open snapshot");
}

void limits() {
    Catalog data;
    for (auto id : {"a", "b", "c", "d", "e", "f", "g"})
        expect(data, {Action::Tab, a, id, {}, "Test"});
    expect(data, {Action::Tab, b, "another", {}, "Test"}, "tab_limit");
    for (int id = 1; id <= 128; ++id) expect(data, {Action::Assign, a, {}, "a", {}, 0, id});
    expect(data, {Action::Assign, a, {}, "a", {}, 0, 1});
    expect(data, {Action::Assign, a, {}, "b", {}, 0, 129});
    expect(data, {Action::Assign, a, {}, "a", {}, 0, 129}, "row_limit");
    check(rows(data.list(data.find(a, "b")), {{Kind::Marker,129}}), "failed move preserves source");
    data.release(a);
    expect(data, {Action::Tab, b, "another", {}, "Test"});
}
}  // namespace

int main() {
    stockMasks();
    tabPictures();
    tabColors();
    navigation();
    limits();
    std::puts("map_catalog_test: passed");
}
