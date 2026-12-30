// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, core/rbf.h), MIT, Copyright (c) 2026
// The modsdk authors (LICENSE here). Unchanged.
// RBF0 documents, the binary element trees GTA VI's interface layouts are made
// of: read one into a tree, change it, write it back.
//
// The format, from our own reading of the game's files (1416 layouts of
// data.rpf, build 1.0.2.1):
//   "RBF0", then FB FF 01 00 in GTA VI (the "wide" marker: u32 and float values
//   take 8 bytes), then tokens up to the root's close:
//   - a struct:  descriptor index (u8), 0x00, [name], three i16 (its shape);
//   - a value:   descriptor index (u8), type (u8), [name], the value:
//                0x10 u32 (8 bytes when wide), 0x20 true, 0x30 false,
//                0x40 float (8 bytes when wide), 0x50 three floats,
//                0x60 string (i16 length, bytes);
//   - a payload: FD FF, i32 length, bytes (an element's text, NUL ended);
//   - a close:   FF FF.
//   A descriptor (a struct's or value's name) is named the first time it is
//   used: its index is then the number of names so far, followed by an i16
//   length and the name's bytes. Later uses give the index alone.
//   A struct's shape is (0, 0, n), n its string values, in all but 1279 of
//   520978 structs (a dictionary entry's integer `key` counts too); we keep a
//   read shape as it was and compute new ones.
//   An XML-style <X value="v"/> is a value token X in its parent, not a struct.
//
// The writer renumbers descriptors in the order the tree uses them, so nodes
// can be added, copied and removed anywhere. An unchanged tree writes back
// byte for byte.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace modsdk::rbf {

struct Node {
    enum class Kind : uint8_t { Struct, Value, Payload };
    Kind kind = Kind::Struct;
    std::string name;            // the descriptor; empty for a payload
    uint8_t type = 0;            // a value's type byte (0x10 to 0x60)
    int16_t shape[3] = {0, 0, 0};  // a struct's
    std::vector<uint8_t> data;   // a value's bytes as stored (a string's without its length); a payload's bytes
    std::vector<Node> children;  // a struct's tokens, in stream order

    // A struct's first child struct called `child`, or nullptr.
    Node* child(std::string_view child);
    const Node* child(std::string_view child) const;
    // A struct's payload as text (to its first NUL); "" without one.
    std::string text() const;
    // Sets a struct's payload to `text` and a NUL, adding the payload if it has none.
    void set_text(std::string_view text);
    // A value's string ("" for other types).
    std::string string() const;
};

struct Document {
    bool wide = false;
    Node root;
};

// Reads `size` bytes. On failure returns false and says why in `error`.
bool parse(const uint8_t* bytes, size_t size, Document& out, std::string* error);

// Writes the document. Returns false (and says why) only when it uses more
// names than an index can hold (0xFD and up are markers).
bool write(const Document& doc, std::vector<uint8_t>& out, std::string* error);

// A struct called `name` holding a payload of `text`: an element such as
// <Name>PREFAB_List_Item_Mods</Name>.
Node element(std::string_view name, std::string_view text);

// The first struct in `root` (itself included, depth first) with a child
// element <Name> whose text is `name`, or nullptr.
Node* find_named(Node& root, std::string_view name);

// The shape the game's files give a struct: (0, 0, its attributes), which are
// its string values and its `key` (a dictionary entry's).
void compute_shape(Node& node);

// Values as GTA VI's wide documents store them, e.g. <Min value="0.0"/> is
// value("Min", 0.0) in its parent.
Node value_int(std::string_view name, int64_t v);   // 0x10, 8 bytes
Node value_double(std::string_view name, double v);  // 0x40, 8 bytes
Node value_bool(std::string_view name, bool v);      // 0x20 / 0x30
Node value_string(std::string_view name, std::string_view v);  // 0x60

// A struct called `name` with the given children, its shape computed.
Node make(std::string_view name, std::vector<Node> children);
// The same with a type attribute first: <Item type="UIText">...</Item>.
Node make_typed(std::string_view name, std::string_view type, std::vector<Node> children);

// The struct in `root` (itself included) whose children hold `child`, or nullptr.
Node* parent_of(Node& root, const Node* child);

}  // namespace modsdk::rbf
