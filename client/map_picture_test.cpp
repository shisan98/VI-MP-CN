// The part of map_picture.h that needs neither the game nor Windows: which icons are files, and the fitting.
#include "map_picture.h"

#include <cstdio>
#include <cstdlib>

namespace {
using namespace map_picture;

void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    std::exit(1);
}

std::vector<uint8_t> plain(uint32_t w, uint32_t h, uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    std::vector<uint8_t> out;
    for (uint32_t i = 0; i < w * h; ++i) out.insert(out.end(), {r, g, b, a});
    return out;
}
const uint8_t* at(const std::vector<uint8_t>& p, uint32_t x, uint32_t y) { return &p[(std::size_t(y) * kSide + x) * 4]; }

void files() {
    check(isFile("html/bank.png") && isFile("BANK.PNG"), "a path to a PNG");
    for (const char* s : {"", ".png", "filter_story", "0x9F9F2856EB95939E", "bank.jpg", "a/b", "png", "bankpng"})
        check(!isFile(s), s);
    check(!isFile(std::string(130, 'a') + ".png"), "too long");
}

void fitting() {
    std::vector<uint8_t> out;
    constexpr uint32_t last = kSide - kInset - 1;
    for (const uint32_t n : {1u, 7u, 76u, 128u, 1024u}) {
        check(fit(plain(n, n, 200, 100, 50, 255), n, n, out) && out.size() == kSide * kSide * 4, "square");
        for (const uint32_t p : {kInset, kSide / 2, last}) {
            const uint8_t* c = at(out, p, p);
            check(c[0] == 200 && c[1] == 100 && c[2] == 50 && c[3] == 255, "colour kept at every size");
        }
        check(!at(out, kInset - 1, 64)[3] && !at(out, last + 1, 64)[3] && !at(out, 64, kInset - 1)[3], "clear border");
    }
    check(fit(plain(200, 100, 1, 2, 3, 255), 200, 100, out), "wide");
    check(at(out, kInset, 64)[3] == 255 && !at(out, 64, 44)[3] && at(out, 64, 45)[3] == 255 && at(out, 64, 82)[3] == 255 &&
              !at(out, 64, 83)[3], "a wide picture keeps its proportions, in the middle");
    check(fit(plain(1, 1024, 9, 9, 9, 255), 1, 1024, out), "a line is at least one pixel wide");

    // White on clear black: the edge must stay white, only fainter.
    auto edge = plain(152, 152, 0, 0, 0, 0);
    for (uint32_t y = 0; y < 152; ++y)
        for (uint32_t x = 75; x < 152; ++x)
            for (int c = 0; c < 4; ++c) edge[(y * 152 + x) * 4 + c] = 255;
    check(fit(edge, 152, 152, out), "edge");
    const uint8_t* mixed = at(out, kInset + 37, 64);
    check(mixed[0] == 255 && mixed[3] > 100 && mixed[3] < 150, "no dark line on the edge");
    check(at(out, kInset + 5, 64)[0] == 255 && !at(out, kInset + 5, 64)[3], "clear pixels are white");

    check(!fit({}, 0, 0, out) && !fit(plain(4, 4, 0, 0, 0, 0), 4, 5, out) &&
              !fit(plain(1025, 1, 0, 0, 0, 0), 1025, 1, out), "sizes refused");
}
}  // namespace

int main() {
    files();
    fitting();
    check(digest({1, 2}) != digest({2, 1}), "digest");
    std::puts("map pictures ok");
}
