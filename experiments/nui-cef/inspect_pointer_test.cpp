// When the mouse reaches the pages for DevTools' element picker (inspect_pointer.h).
#include "inspect_pointer.h"

#include <cstdio>

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    if (ok) return;
    ++failures;
    std::fprintf(stderr, "FAILED: %s\n", what);
}
}  // namespace

int main() {
    InspectPointer p;
    auto out = p.step({true, true, false});
    check(!out.move && !out.leave, "playing: the pages get nothing");
    out = p.step({true, true, true});
    check(!out.move && !out.down, "playing: no click either");
    p.step({true, true, false});

    out = p.step({true, false, false});
    check(out.move && !out.down, "DevTools in front: the pages follow the mouse over the game");
    out = p.step({true, true, true});
    check(out.move && out.down && !out.up, "the click that brings the game to the front picks");
    out = p.step({true, true, true});
    check(out.move && !out.down && !out.up, "one press is one click");
    out = p.step({true, true, false});
    check(out.up && !out.leave, "its release reaches the page");
    out = p.step({true, true, false});
    check(out.leave && !out.move, "then the game has the mouse again");
    out = p.step({true, true, true});
    check(!out.move && !out.down && !out.leave, "and its next click");
    p.step({true, true, false});

    p.step({true, false, false});
    out = p.step({false, false, false});
    check(out.leave && !out.move, "off the window the highlight goes");
    check(!p.step({false, false, true}).down, "a click elsewhere is not the pages'");
    out = p.step({true, false, true});
    check(out.move && !out.down, "a press that began elsewhere is not a click here");
    p.step({true, false, false});

    p.step({true, false, true});
    out = p.step({false, false, false});
    check(out.up && !out.move, "a press let go outside still ends");

    if (failures) return 1;
    std::puts("inspect pointer: ok");
    return 0;
}
