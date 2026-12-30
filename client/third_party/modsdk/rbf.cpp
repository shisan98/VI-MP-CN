// From modsdk (https://git.gtahub.st/jack/mod-sdk, commit f969a7de, core/rbf.cpp), MIT, Copyright (c) 2026
// The modsdk authors (LICENSE here). Unchanged.
#include "rbf.h"

#include <cstring>
#include <unordered_map>

namespace modsdk::rbf {

namespace {

constexpr uint8_t kMagic[4] = {'R', 'B', 'F', '0'};
constexpr uint8_t kWide[4] = {0xFB, 0xFF, 0x01, 0x00};
constexpr uint8_t kClose = 0xFF;
constexpr uint8_t kPayload = 0xFD;
constexpr size_t kMostNames = 0xFD;  // indices 0xFD and up are markers

class Reader {
public:
    Reader(const uint8_t* bytes, size_t size) : p_(bytes), size_(size) {}

    bool parse(Document& doc, std::string* error) {
        if (size_ < 4 || memcmp(p_, kMagic, 4) != 0) return fail(error, "not an RBF0 document");
        at_ = 4;
        doc.wide = size_ >= 8 && memcmp(p_ + 4, kWide, 4) == 0;
        if (doc.wide) at_ = 8;
        wide_ = doc.wide;
        std::vector<Node*> open;
        bool have_root = false;
        while (at_ < size_) {
            uint8_t index = 0;
            if (!u8(index)) return fail(error, "cut short");
            if (index == kClose) {
                uint8_t second = 0;
                if (!u8(second) || second != kClose) return fail(error, "a close marker without its second byte");
                if (open.empty()) return fail(error, "a close with no struct open");
                open.pop_back();
                if (open.empty()) {
                    if (at_ != size_) return fail(error, "bytes after the root's close");
                    return true;
                }
                continue;
            }
            if (index == kPayload) {
                uint8_t second = 0;
                int32_t length = 0;
                if (!u8(second) || second != kClose) return fail(error, "a payload marker without its second byte");
                if (!i32(length) || length < 0 || static_cast<size_t>(length) > size_ - at_)
                    return fail(error, "a payload past the end");
                if (open.empty()) return fail(error, "a payload outside any struct");
                Node node;
                node.kind = Node::Kind::Payload;
                node.data.assign(p_ + at_, p_ + at_ + length);
                at_ += static_cast<size_t>(length);
                open.back()->children.push_back(std::move(node));
                continue;
            }
            uint8_t type = 0;
            if (!u8(type)) return fail(error, "cut short");
            if (index == names_.size()) {
                int16_t length = 0;
                if (!i16(length) || length < 0 || static_cast<size_t>(length) > size_ - at_)
                    return fail(error, "a name past the end");
                names_.emplace_back(reinterpret_cast<const char*>(p_ + at_), static_cast<size_t>(length));
                at_ += static_cast<size_t>(length);
            } else if (index > names_.size()) {
                return fail(error, "a name index past the names read so far");
            }
            Node node;
            node.name = names_[index];
            if (type == 0) {
                for (int16_t& s : node.shape)
                    if (!i16(s)) return fail(error, "cut short in a struct's shape");
                if (open.empty()) {
                    if (have_root) return fail(error, "a second root");
                    have_root = true;
                    doc.root = std::move(node);
                    open.push_back(&doc.root);
                } else {
                    open.back()->children.push_back(std::move(node));
                    open.push_back(&open.back()->children.back());
                }
                continue;
            }
            if (open.empty()) return fail(error, "a value outside any struct");
            node.kind = Node::Kind::Value;
            node.type = type;
            size_t length = 0;
            switch (type) {
                case 0x10:
                case 0x40: length = wide_ ? 8 : 4; break;
                case 0x20:
                case 0x30: length = 0; break;
                case 0x50: length = 12; break;
                case 0x60: {
                    int16_t n = 0;
                    if (!i16(n) || n < 0) return fail(error, "a string's length past the end");
                    length = static_cast<size_t>(n);
                    break;
                }
                default: return fail(error, "a value of an unknown type");
            }
            if (length > size_ - at_) return fail(error, "a value past the end");
            node.data.assign(p_ + at_, p_ + at_ + length);
            at_ += length;
            open.back()->children.push_back(std::move(node));
        }
        return fail(error, "the root is never closed");
    }

private:
    static bool fail(std::string* error, const char* why) {
        if (error != nullptr) *error = why;
        return false;
    }
    bool u8(uint8_t& v) {
        if (size_ - at_ < 1) return false;
        v = p_[at_++];
        return true;
    }
    bool i16(int16_t& v) {
        if (size_ - at_ < 2) return false;
        memcpy(&v, p_ + at_, 2);
        at_ += 2;
        return true;
    }
    bool i32(int32_t& v) {
        if (size_ - at_ < 4) return false;
        memcpy(&v, p_ + at_, 4);
        at_ += 4;
        return true;
    }

    const uint8_t* p_;
    size_t size_;
    size_t at_ = 0;
    bool wide_ = false;
    std::vector<std::string> names_;
};

class Writer {
public:
    explicit Writer(std::vector<uint8_t>& out) : out_(out) {}

    bool node(const Node& n) {
        if (n.kind == Node::Kind::Payload) {
            out_.push_back(kPayload);
            out_.push_back(kClose);
            put(static_cast<int32_t>(n.data.size()));
            out_.insert(out_.end(), n.data.begin(), n.data.end());
            return true;
        }
        bool is_struct = n.kind == Node::Kind::Struct;
        if (!name(n.name, is_struct ? uint8_t{0} : n.type)) return false;
        if (is_struct) {
            for (int16_t s : n.shape) put(s);
            for (const Node& c : n.children)
                if (!node(c)) return false;
            out_.push_back(kClose);
            out_.push_back(kClose);
            return true;
        }
        if (n.type == 0x60) put(static_cast<int16_t>(n.data.size()));
        out_.insert(out_.end(), n.data.begin(), n.data.end());
        return true;
    }

private:
    bool name(const std::string& text, uint8_t type) {
        auto found = indices_.find(text);
        if (found != indices_.end()) {
            out_.push_back(found->second);
            out_.push_back(type);
            return true;
        }
        if (indices_.size() >= kMostNames) return false;
        auto index = static_cast<uint8_t>(indices_.size());
        indices_.emplace(text, index);
        out_.push_back(index);
        out_.push_back(type);
        put(static_cast<int16_t>(text.size()));
        out_.insert(out_.end(), text.begin(), text.end());
        return true;
    }
    template <typename T>
    void put(T v) {
        uint8_t b[sizeof(T)];
        memcpy(b, &v, sizeof(T));
        out_.insert(out_.end(), b, b + sizeof(T));
    }

    std::vector<uint8_t>& out_;
    std::unordered_map<std::string, uint8_t> indices_;
};

}  // namespace

Node* Node::child(std::string_view child_name) {
    for (Node& c : children)
        if (c.kind == Kind::Struct && c.name == child_name) return &c;
    return nullptr;
}

const Node* Node::child(std::string_view child_name) const {
    return const_cast<Node*>(this)->child(child_name);
}

std::string Node::text() const {
    for (const Node& c : children) {
        if (c.kind != Kind::Payload) continue;
        size_t end = 0;
        while (end < c.data.size() && c.data[end] != 0) ++end;
        return std::string(reinterpret_cast<const char*>(c.data.data()), end);
    }
    return {};
}

void Node::set_text(std::string_view value) {
    std::vector<uint8_t> bytes(value.begin(), value.end());
    bytes.push_back(0);
    for (Node& c : children) {
        if (c.kind == Kind::Payload) {
            c.data = std::move(bytes);
            return;
        }
    }
    Node payload;
    payload.kind = Kind::Payload;
    payload.data = std::move(bytes);
    children.push_back(std::move(payload));
}

std::string Node::string() const {
    if (kind != Kind::Value || type != 0x60) return {};
    return std::string(data.begin(), data.end());
}

bool parse(const uint8_t* bytes, size_t size, Document& out, std::string* error) {
    out = Document{};
    if (bytes == nullptr) {
        if (error != nullptr) *error = "no bytes";
        return false;
    }
    return Reader(bytes, size).parse(out, error);
}

bool write(const Document& doc, std::vector<uint8_t>& out, std::string* error) {
    out.clear();
    out.insert(out.end(), kMagic, kMagic + 4);
    if (doc.wide) out.insert(out.end(), kWide, kWide + 4);
    if (!Writer(out).node(doc.root)) {
        if (error != nullptr) *error = "more names than an index can hold";
        out.clear();
        return false;
    }
    return true;
}

Node element(std::string_view name, std::string_view text) {
    Node node;
    node.name = name;
    node.set_text(text);
    compute_shape(node);
    return node;
}

Node* find_named(Node& root, std::string_view name) {
    if (root.kind != Node::Kind::Struct) return nullptr;
    if (const Node* n = root.child("Name"); n != nullptr && n->text() == name) return &root;
    for (Node& c : root.children)
        if (Node* found = find_named(c, name)) return found;
    return nullptr;
}

void compute_shape(Node& node) {
    int16_t attributes = 0;
    for (const Node& c : node.children)
        if (c.kind == Node::Kind::Value && (c.type == 0x60 || c.name == "key")) ++attributes;
    node.shape[0] = 0;
    node.shape[1] = 0;
    node.shape[2] = attributes;
}

namespace {

Node value_of(std::string_view name, uint8_t type, const void* bytes, size_t size) {
    Node node;
    node.kind = Node::Kind::Value;
    node.name = name;
    node.type = type;
    auto* p = static_cast<const uint8_t*>(bytes);
    node.data.assign(p, p + size);
    return node;
}

}  // namespace

Node value_int(std::string_view name, int64_t v) { return value_of(name, 0x10, &v, sizeof(v)); }

Node value_double(std::string_view name, double v) { return value_of(name, 0x40, &v, sizeof(v)); }

Node value_bool(std::string_view name, bool v) { return value_of(name, v ? 0x20 : 0x30, nullptr, 0); }

Node value_string(std::string_view name, std::string_view v) { return value_of(name, 0x60, v.data(), v.size()); }

Node make(std::string_view name, std::vector<Node> children) {
    Node node;
    node.name = name;
    node.children = std::move(children);
    compute_shape(node);
    return node;
}

Node make_typed(std::string_view name, std::string_view type, std::vector<Node> children) {
    children.insert(children.begin(), value_string("type", type));
    return make(name, std::move(children));
}

Node* parent_of(Node& root, const Node* child) {
    for (Node& c : root.children) {
        if (&c == child) return &root;
        if (c.kind == Node::Kind::Struct)
            if (Node* found = parent_of(c, child)) return found;
    }
    return nullptr;
}

}  // namespace modsdk::rbf
