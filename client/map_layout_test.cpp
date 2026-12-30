// map_layout.h: the changes to the game's map screen, on small documents of the same shape, no game.
// VIMP_SAMPLE_MAP_MAIN and VIMP_SAMPLE_MAP_OVERLAY may name the game's own (from your own copy) for the full test.
#include "third_party/modsdk/rbf.cpp"
#include "map_layout.cpp"

#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

using namespace map_layout;

static int failures = 0;
#define CHECK(x) do { if (!(x)) { ++failures; std::printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

static Node object(const char* name, std::vector<Node> more = {}) {
    std::vector<Node> c = {rbf::element("Name", name)};
    for (auto& m : more) c.push_back(std::move(m));
    return rbf::make_typed("Item", "rage__fwuiPanel", std::move(c));
}
static Node visibleFrom(const char* path) {
    return rbf::make("Item", {rbf::make("MemberPath", {rbf::element("Path", "Visible")}), rbf::make("BindingSetup", {rbf::element("Path", path)})});
}
static Node children(std::vector<Node> c) { return rbf::make("Children", std::move(c)); }
static std::vector<uint8_t> bytes(Node root) {
    Document d;
    d.wide = true;
    d.root = std::move(root);
    std::vector<uint8_t> out;
    CHECK(rbf::write(d, out, nullptr));
    return out;
}
static const Node* named(const Document& d, const char* name) { return rbf::find_named(const_cast<Node&>(d.root), name); }
static bool shown(const Node* n) {
    if (!n) return false;
    for (auto& c : n->children) if (c.name == "Visible") return c.type == 0x20;
    return true;
}
// What its Visible follows.
static std::string source(const Node* n) {
    std::string found;
    if (n && n->child("BindingSet"))
        for (auto& link : n->child("BindingSet")->child("LinkRequests")->children)
            if (link.child("MemberPath")->child("Path")->text() == "Visible") found += link.child("BindingSetup")->child("Path")->text() + ";";
    return found;
}
static bool inverted(const Node* n) {
    if (!n || !n->child("BindingSet")) return false;
    const Node* rule = n->child("BindingSet")->child("LinkRequests")->child("Item")->child("Converter");
    for (auto& c : rule->children) if (c.name == "Invert") return c.type == 0x20;
    return false;
}

static void checkMain(const std::vector<uint8_t>& game) {
    CHECK(which(game.data(), game.size()) == Screen::Main);
    std::vector<uint8_t> out;
    std::string why;
    Document d;
    CHECK(build(game.data(), game.size(), kBrief | kProgress, out, &why));
    CHECK(rbf::parse(out.data(), out.size(), d, &why));
    for (const char* n : {"PRE_Tab_Brief", "PRE_Tab_Progress", "ICON_Left", "ICON_right", "PAN_ClickableLeft", "PAN_ClickableRight"}) CHECK(!shown(named(d, n)));
    CHECK(shown(named(d, "PRE_Tab_Map")));
    CHECK(source(named(d, "PRE_Tab_Progress")).empty());  // no longer what the game had it follow
    const Node* caption = named(d, "PRE_Vimp_Caption");
    CHECK(caption && !caption->child("BindingSet") && caption->child("BehaviorSet"));
    CHECK(caption && rbf::find_named(const_cast<Node&>(*caption), "PRE_TooltipLabel"));
    CHECK(source(named(d, "PAN_Vimp_Caption_Right")) == "ScreenPositionX;" && source(named(d, "PAN_Vimp_Caption_Left")) == "ScreenPositionX;");
    CHECK(inverted(named(d, "PAN_Vimp_Caption_Right")) && !inverted(named(d, "PAN_Vimp_Caption_Left")));  // one at a time
    CHECK(named(d, "PRE_Map_Cursor") && named(d, "IMG_MapCrosshair"));
    int labels = 0;
    std::vector<const Node*> todo{&d.root};
    while (!todo.empty()) {
        const Node* n = todo.back();
        todo.pop_back();
        if (n->child("Name") && n->child("Name")->text() == "PRE_TooltipLabel") ++labels;
        for (auto& c : n->children) todo.push_back(&c);
    }
    CHECK(labels == 2);  // the game's own place is empty
    CHECK(build(game.data(), game.size(), kBrief, out, &why) && rbf::parse(out.data(), out.size(), d, &why));
    CHECK(!shown(named(d, "PRE_Tab_Brief")) && shown(named(d, "PRE_Tab_Progress")) && shown(named(d, "ICON_Left")));
}

static void checkOverlay(const std::vector<uint8_t>& game) {
    CHECK(which(game.data(), game.size()) == Screen::Overlay);
    std::vector<uint8_t> out;
    Document d;
    CHECK(build(game.data(), game.size(), kCash, out, nullptr) && rbf::parse(out.data(), out.size(), d, nullptr));
    CHECK(!shown(named(d, "STACK_Cash_Counters_Container")));
    CHECK(build(game.data(), game.size(), 0, out, nullptr) && rbf::parse(out.data(), out.size(), d, nullptr));
    CHECK(shown(named(d, "STACK_Cash_Counters_Container")));
}

static std::vector<uint8_t> file(const char* variable) {
    const char* path = std::getenv(variable);
    if (!path) return {};
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

int main() {
    Node progress = object("PRE_Tab_Progress");
    progress.children.insert(progress.children.begin() + 1, rbf::make("BindingSet", {rbf::make("LinkRequests", {visibleFrom("_x")})}));
    Node label = object("PRE_TooltipLabel", {rbf::value_bool("Visible", false)});
    label.children.insert(label.children.begin() + 1, rbf::make("LayoutParams", {rbf::value_double("width", 1072),
        rbf::element("widthContentMode", "CONTENT_MODE_RAW"), rbf::element("horizontalAlignment", "HALIGN_LEFT")}));
    Node place = object("PAN_Map_Cursor", {children({object("IMG_MapCrosshair")})});
    place.children.insert(place.children.begin() + 1, rbf::make("BindingSet", {rbf::make("LinkRequests", {})}));
    Node cursorObject = object("PRE_Map_Cursor", {children({object("CV_Map_Cursor", {children({place})})})});
    cursorObject.children.insert(cursorObject.children.begin() + 1, rbf::make("BindingSet", {rbf::make("LinkRequests", {visibleFrom("_hover")})}));
    cursorObject.children.insert(cursorObject.children.begin() + 1, rbf::make("BehaviorSet", {rbf::make("Behaviors", {})}));
    const auto main = bytes(rbf::make("UIScreen", {children({object("SUB_Map", {children({object("GRD_CenterSplit", {children({label})}), cursorObject})}),
        object("PRE_Header_Tabs", {children({object("PRE_Tab_Map"), object("PRE_Tab_Brief"), progress, object("ICON_Left"),
        object("PAN_ClickableLeft"), object("ICON_right"), object("PAN_ClickableRight")})})})}));
    checkMain(main);
    checkOverlay(bytes(rbf::make("uiSafezone", {rbf::element("Name", "SFZ_Map_Overlay"), children({object("STACK_Cash_Counters_Container")})})));
    if (auto real = file("VIMP_SAMPLE_MAP_MAIN"); !real.empty()) checkMain(real);
    if (auto real = file("VIMP_SAMPLE_MAP_OVERLAY"); !real.empty()) checkOverlay(real);

    std::vector<uint8_t> out;
    CHECK(which(nullptr, 0) == Screen::None && !build(out.data(), 0, 0, out, nullptr));
    auto cut = main;
    cut.resize(cut.size() / 2);
    CHECK(!build(cut.data(), cut.size(), 0, out, nullptr));

    int a = 0, b = 0;
    CHECK(setVisible(&a, "clock", false) && hidden() == 0);
    CHECK(!setVisible(&a, "cash", false) && !setVisible(&b, "cash", false) && !setVisible(&b, "brief", false));
    CHECK(hidden() == (kCash | kBrief));
    CHECK(!setVisible(&b, "cash", true) && hidden() == (kCash | kBrief));  // the other one still hides it
    release(&a);
    CHECK(hidden() == kBrief);
    release(&b);
    CHECK(hidden() == 0);
    if (!failures) std::puts("map_layout_test: passed");
    return failures != 0;
}
