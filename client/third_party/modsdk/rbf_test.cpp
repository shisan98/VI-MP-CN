// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, tests/test_rbf.cpp), MIT, Copyright (c) 2026
// The modsdk authors (LICENSE here). VI:MP: VIMP_SAMPLE_RBF.
// The RBF0 reader and writer, on documents built here and, when
// VIMP_SAMPLE_RBF names one of the game's layouts (a file the player
// extracted from their own copy; nothing of the game is in this repository),
// on that file: it must write back byte for byte, and survive an edit.

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "rbf.h"

using modsdk::rbf::Document;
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

// Byte builders for hand-made documents.
struct Bytes {
    std::vector<uint8_t> b;
    Bytes& raw(std::initializer_list<uint8_t> v) {
        b.insert(b.end(), v);
        return *this;
    }
    Bytes& i16(int16_t v) { return raw({static_cast<uint8_t>(v), static_cast<uint8_t>(v >> 8)}); }
    Bytes& text(const char* s) {
        size_t n = strlen(s);
        i16(static_cast<int16_t>(n));
        b.insert(b.end(), s, s + n);
        return *this;
    }
    Bytes& payload(const char* s) {  // FD FF, i32 length, the text and a NUL
        size_t n = strlen(s) + 1;
        raw({0xFD, 0xFF, static_cast<uint8_t>(n), 0, 0, 0});
        b.insert(b.end(), s, s + n);
        return *this;
    }
};

// <Root><Item type="Panel"><Name>A</Name><Visible value=false/></Item><Item><Name>B</Name></Item></Root>
// in GTA VI's wide form: names 0 Root, 1 Item, 2 type, 3 Name, 4 Visible.
std::vector<uint8_t> sample() {
    Bytes d;
    d.raw({'R', 'B', 'F', '0', 0xFB, 0xFF, 0x01, 0x00});
    d.raw({0, 0}).text("Root").i16(0).i16(0).i16(0);
    d.raw({1, 0}).text("Item").i16(0).i16(0).i16(1);
    d.raw({2, 0x60}).text("type").text("Panel");
    d.raw({3, 0}).text("Name").i16(0).i16(0).i16(0).payload("A").raw({0xFF, 0xFF});
    d.raw({4, 0x30}).text("Visible");
    d.raw({0xFF, 0xFF});
    d.raw({1, 0}).i16(0).i16(0).i16(0);
    d.raw({3, 0}).i16(0).i16(0).i16(0).payload("B").raw({0xFF, 0xFF});
    d.raw({0xFF, 0xFF});
    d.raw({0xFF, 0xFF});
    return d.b;
}

void test_round_trip() {
    std::vector<uint8_t> in = sample();
    Document doc;
    std::string error;
    check(modsdk::rbf::parse(in.data(), in.size(), doc, &error), "the sample parses: " + error);
    check(doc.wide, "the sample is wide");
    check(doc.root.name == "Root" && doc.root.children.size() == 2, "the root has its two items");
    Node* a = modsdk::rbf::find_named(doc.root, "A");
    check(a != nullptr && a->children.front().string() == "Panel", "item A and its type are found");
    check(a != nullptr && a->child("Visible") == nullptr, "a value is not a child struct");
    std::vector<uint8_t> out;
    check(modsdk::rbf::write(doc, out, &error), "the sample writes");
    check(out == in, "an unchanged document writes back byte for byte");
}

void test_edit_renumbers_names() {
    std::vector<uint8_t> in = sample();
    Document doc;
    check(modsdk::rbf::parse(in.data(), in.size(), doc, nullptr), "the sample parses for the edit");
    // A copy of A, renamed, with a new element whose name the document has not
    // used yet, placed first: every name after it must move up one index.
    Node copy = *modsdk::rbf::find_named(doc.root, "A");
    copy.child("Name")->set_text("Mods");
    copy.children.insert(copy.children.begin() + 1, modsdk::rbf::element("RawText", "Mods label"));
    doc.root.children.insert(doc.root.children.begin(), copy);
    std::vector<uint8_t> out;
    check(modsdk::rbf::write(doc, out, nullptr), "the edited document writes");
    Document again;
    std::string error;
    check(modsdk::rbf::parse(out.data(), out.size(), again, &error), "the edited document parses: " + error);
    check(again.root.children.size() == 3, "the edited root has three items");
    Node* mods = modsdk::rbf::find_named(again.root, "Mods");
    check(mods != nullptr && mods->child("RawText") != nullptr && mods->child("RawText")->text() == "Mods label",
          "the new element reads back");
    check(modsdk::rbf::find_named(again.root, "A") != nullptr && modsdk::rbf::find_named(again.root, "B") != nullptr,
          "the old items are still there");
    check(mods != nullptr && mods->shape[2] == 1, "the copy keeps its shape (one string value)");
    std::vector<uint8_t> twice;
    check(modsdk::rbf::write(again, twice, nullptr) && twice == out, "the edited document round-trips");
}

void test_refuses_broken_input() {
    std::vector<uint8_t> in = sample();
    Document doc;
    std::string error;
    for (size_t cut : {size_t{0}, size_t{3}, size_t{8}, size_t{20}, in.size() - 1}) {
        check(!modsdk::rbf::parse(in.data(), cut, doc, &error), "a document cut to " + std::to_string(cut) + " is refused");
    }
    std::vector<uint8_t> extra = in;
    extra.push_back(0);
    check(!modsdk::rbf::parse(extra.data(), extra.size(), doc, &error), "bytes after the root are refused");
    std::vector<uint8_t> bad = in;
    bad[8] = 7;  // the root's name index past the names read so far
    check(!modsdk::rbf::parse(bad.data(), bad.size(), doc, &error), "an unknown name index is refused");
}

void test_too_many_names() {
    Document doc;
    doc.wide = true;
    doc.root.name = "Root";
    for (int i = 0; i < 0x101; ++i) {
        Node n;
        n.name = "N" + std::to_string(i);
        doc.root.children.push_back(n);
    }
    std::vector<uint8_t> out;
    std::string error;
    check(!modsdk::rbf::write(doc, out, &error) && out.empty(), "more names than an index holds are refused");
}

void test_game_layout() {
    const char* path = std::getenv("VIMP_SAMPLE_RBF");
    if (path == nullptr || *path == 0) {
        std::printf("SKIPPED test_game_layout: VIMP_SAMPLE_RBF is not set\n");
        return;
    }
    std::ifstream f(path, std::ios::binary);
    std::vector<uint8_t> in((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    Document doc;
    std::string error;
    check(modsdk::rbf::parse(in.data(), in.size(), doc, &error), std::string("the game's layout parses: ") + error);
    std::vector<uint8_t> out;
    check(modsdk::rbf::write(doc, out, &error) && out == in, "the game's layout writes back byte for byte");
    // The pause menu, when that is the sample: add a copy of Settings after it.
    Node* settings = modsdk::rbf::find_named(doc.root, "PREFAB_List_Item_Settings");
    if (settings == nullptr) {
        std::printf("note: the sample is not the pause menu; the edit is not tried\n");
        return;
    }
    Node copy = *settings;
    copy.child("Name")->set_text("PREFAB_List_Item_Mods");
    // Find the list that holds Settings, and insert the copy after it.
    Node* list = nullptr;
    std::vector<Node*> todo{&doc.root};
    while (!todo.empty() && list == nullptr) {
        Node* n = todo.back();
        todo.pop_back();
        for (Node& c : n->children) {
            if (&c == settings) list = n;
            if (c.kind == Node::Kind::Struct) todo.push_back(&c);
        }
    }
    check(list != nullptr, "the list that holds Settings is found");
    if (list == nullptr) return;
    size_t at = static_cast<size_t>(settings - list->children.data());
    list->children.insert(list->children.begin() + static_cast<std::ptrdiff_t>(at) + 1, copy);
    check(modsdk::rbf::write(doc, out, &error), "the edited layout writes");
    Document again;
    check(modsdk::rbf::parse(out.data(), out.size(), again, &error), "the edited layout parses: " + error);
    check(modsdk::rbf::find_named(again.root, "PREFAB_List_Item_Mods") != nullptr &&
              modsdk::rbf::find_named(again.root, "PREFAB_List_Item_Settings") != nullptr,
          "both entries are in the edited layout");
}

}  // namespace

int main() {
    test_round_trip();
    test_edit_renumbers_names();
    test_refuses_broken_input();
    test_too_many_names();
    test_game_layout();
    std::printf("%d checks, %d failed\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
