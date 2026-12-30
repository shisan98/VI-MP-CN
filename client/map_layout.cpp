#include "map_layout.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <mutex>

#include "third_party/modsdk/rbf.h"

namespace map_layout {
namespace {
using modsdk::rbf::Document;
using modsdk::rbf::Node;
namespace rbf = modsdk::rbf;

bool contains(std::string_view all, std::string_view text) { return all.find(text) != std::string_view::npos; }

void erase(Node& in, std::string_view name) {
    auto& c = in.children;
    c.erase(std::remove_if(c.begin(), c.end(), [&](const Node& n) { return n.name == name; }), c.end());
}

// Takes what the object's Visible follows away from it, then hides it.
void hide(Node& object) {
    Node* set = object.child("BindingSet");
    if (Node* links = set ? set->child("LinkRequests") : nullptr) {
        auto& all = links->children;
        all.erase(std::remove_if(all.begin(), all.end(), [](const Node& n) {
            const Node* member = n.child("MemberPath");
            const Node* path = member ? member->child("Path") : nullptr;
            return path && path->text() == "Visible";
        }), all.end());
        if (all.empty()) erase(object, "BindingSet");
    }
    erase(object, "Visible");
    auto name = std::find_if(object.children.begin(), object.children.end(), [](const Node& n) { return n.name == "Name"; });
    object.children.insert(name == object.children.end() ? name : name + 1, rbf::value_bool("Visible", false));
}

// Visible while the cursor is past kCaptionFlip (left), or while it is not (right). The path starts at the cursor, as
// those of the game's own crosshair do.
Node onSide(bool left) {
    std::vector<Node> rule = {rbf::make_typed("TargetValue", "rage__fwuiValueFloat", {rbf::value_double("value", kCaptionFlip)}),
                              rbf::element("Operator", "GREATER")};
    if (!left) rule.push_back(rbf::value_bool("Invert", true));
    return rbf::make("BindingSet", {rbf::make("LinkRequests", {rbf::make("Item", {
        rbf::make("MemberPath", {rbf::element("PathType", "PATH_LOCAL"), rbf::element("Path", "Visible")}),
        rbf::make("BindingSetup", {rbf::element("Path", "ScreenPositionX")}),
        rbf::make_typed("Converter", "rage__fwuiBoolValueConversion", std::move(rule))})})});
}

// A box beside the cursor with the caption at its near end. The box's middle is the cursor's height.
Node captionBox(const Node& label, bool left) {
    constexpr double kGap = 142, kWide = 1500, kHigh = 600;  // the gap the game leaves beside its own cursor
    Node text = label;
    if (Node* params = text.child("LayoutParams"); params && left) {
        if (Node* align = params->child("horizontalAlignment")) align->set_text("HALIGN_RIGHT");
        // The game gives it a fixed width; here it has to end at the cursor, so it takes its text's.
        erase(*params, "width");
        if (Node* mode = params->child("widthContentMode")) mode->set_text("CONTENT_MODE_AUTO");
        // The game ends the left box at the cursor whatever its left margin says, so the gap is the text's own.
        params->children.insert(params->children.begin(), rbf::value_double("rightMargin", kGap));
    }
    return rbf::make_typed("Item", "rage__fwuiPanel", {
        rbf::make("LayoutParams", {
            rbf::value_double("leftMargin", left ? -(kGap + kWide) : kGap), rbf::value_double("topMargin", -kHigh / 2),
            rbf::value_double("width", kWide), rbf::value_double("height", kHigh),
            rbf::element("widthContentMode", "CONTENT_MODE_RAW"), rbf::element("heightContentMode", "CONTENT_MODE_RAW")}),
        onSide(left),
        rbf::element("Name", left ? "PAN_Vimp_Caption_Left" : "PAN_Vimp_Caption_Right"),
        rbf::make("Children", {std::move(text)})});
}

bool moveCaption(Node& root) {
    Node* label = rbf::find_named(root, "PRE_TooltipLabel");
    Node* cursor = rbf::find_named(root, "PRE_Map_Cursor");
    if (!label || !cursor) return false;
    // The cursor's own canvas and its place on it, without its crosshair and the rule that hides that over a blip.
    Node ours = *cursor;
    erase(ours, "BindingSet");
    Node* canvas = rbf::find_named(ours, "CV_Map_Cursor");
    Node* place = rbf::find_named(ours, "PAN_Map_Cursor");
    if (!canvas || !place || !place->child("Children") || !place->child("BindingSet")) return false;
    ours.child("Name")->set_text("PRE_Vimp_Caption");
    place->child("Children")->children = {captionBox(*label, false), captionBox(*label, true)};
    place->child("Name")->set_text("PAN_Vimp_Caption");
    canvas->child("Name")->set_text("CV_Vimp_Caption");
    Node* from = rbf::parent_of(root, label);
    if (!from) return false;
    from->children.erase(from->children.begin() + (label - from->children.data()));
    cursor = rbf::find_named(root, "PRE_Map_Cursor");
    Node* objects = cursor ? rbf::parent_of(root, cursor) : nullptr;
    if (!objects) return false;
    objects->children.push_back(std::move(ours));
    return true;
}

std::mutex g_lock;
std::map<const void*, uint32_t> g_hidden;
}  // namespace

Screen which(const uint8_t* data, size_t size) {
    if (!data || size < 8 || size > (4u << 20) || std::memcmp(data, "RBF0", 4) != 0) return Screen::None;
    const std::string_view all(reinterpret_cast<const char*>(data), size);
    if (contains(all, "PRE_Tab_Brief") && contains(all, "PRE_Map_Cursor")) return Screen::Main;
    if (contains(all, "SFZ_Map_Overlay") && contains(all, "STACK_Cash_Counters_Container")) return Screen::Overlay;
    return Screen::None;
}

bool build(const uint8_t* data, size_t size, uint32_t hidden, std::vector<uint8_t>& out, std::string* error) {
    const auto fail = [&](const char* why) {
        if (error) *error = why;
        return false;
    };
    const Screen screen = which(data, size);
    if (screen == Screen::None) return fail("not a layout of the map");
    Document doc;
    if (!rbf::parse(data, size, doc, error)) return false;
    if (!doc.wide) return fail("not the kind of document we know");
    std::vector<const char*> gone;
    if (screen == Screen::Overlay) {
        if (hidden & kCash) gone.push_back("STACK_Cash_Counters_Container");
    } else {
        if (hidden & kBrief) gone.push_back("PRE_Tab_Brief");
        if (hidden & kProgress) gone.push_back("PRE_Tab_Progress");
        // Only the map is left: nothing to go to with the buttons beside the pages.
        if ((hidden & kBrief) && (hidden & kProgress)) gone.insert(gone.end(), {"ICON_Left", "PAN_ClickableLeft", "ICON_right", "PAN_ClickableRight"});
        if (!moveCaption(doc.root)) return fail("no caption or cursor");
    }
    for (const char* name : gone) {
        Node* object = rbf::find_named(doc.root, name);
        if (!object) return fail(name);
        hide(*object);
    }
    return rbf::write(doc, out, error);
}

const char* setVisible(const void* owner, std::string_view element, bool visible) {
    const uint32_t bit = element == "brief" ? kBrief : element == "progress" ? kProgress : element == "cash" ? kCash : 0u;
    if (!bit) return "unknown_element";
    std::lock_guard<std::mutex> hold(g_lock);
    if (visible) {
        auto it = g_hidden.find(owner);
        if (it != g_hidden.end() && !(it->second &= ~bit)) g_hidden.erase(it);
    } else {
        g_hidden[owner] |= bit;
    }
    return nullptr;
}

void release(const void* owner) {
    std::lock_guard<std::mutex> hold(g_lock);
    g_hidden.erase(owner);
}

uint32_t hidden() {
    std::lock_guard<std::mutex> hold(g_lock);
    uint32_t all = 0;
    for (const auto& [owner, bits] : g_hidden) all |= bits;
    return all;
}

}  // namespace map_layout
