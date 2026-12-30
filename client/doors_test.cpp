// doors_test: the doors players open and shut (doors.h), no game.
#include <cstdio>

#include "doors.h"

static int checks = 0, failed = 0;
#define CHECK(x) do { ++checks; if (!(x)) { ++failed; std::printf("FAILED %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)
using namespace doors;

struct Door {
    Params k;
    Track t;
    float r = 0;
    bool ours = true;
    uint64_t now = 1000;
    int moves = 0, rests = 0;
    void run(uint64_t ms, float to) {
        const float from = r;
        for (uint64_t t0 = now, end = now + ms; now < end;) {
            now += 100;
            r = from + (to - from) * static_cast<float>(now - t0) / static_cast<float>(ms);
            const Say s = t.step(k, r, [&] { return ours; }, now);
            moves += s == Say::Moves;
            rests += s == Say::Rests;
        }
    }
};

int main() {
    // The bytes proto/src/blob.rs checks too.
    Msg m;
    m.id = 0x0102030405060708ull, m.pos[1] = -2, m.rest = true, m.ratio = 0.5f;
    std::vector<uint8_t> b = write(m);
    CHECK(b.size() == 25 && b[0] == 8 && b[7] == 1 && b[20] == 1 && b[24] == 0x3f);
    Msg n;
    CHECK(read(b, n) && n.id == m.id && n.pos[1] == -2 && n.rest && n.ratio == 0.5f && !n.shut());
    b.push_back(7);
    CHECK(read(b, n));  // what a newer game adds
    b.resize(24);
    CHECK(!read(b, n));
    m.ratio = NAN;
    CHECK(!read(write(m), n));
    m.ratio = 1.5f;
    CHECK(!read(write(m), n));
    m.ratio = 0, m.id = 0;
    CHECK(m.shut() && !read(write(m), n));

    Door d;
    d.run(2000, 0);
    CHECK(d.moves == 0 && d.rests == 0);
    d.run(1000, 0.9f);  // we open it
    CHECK(d.moves >= 4 && d.moves <= 6 && d.rests == 0);
    d.run(2000, 0.9f);
    CHECK(d.rests == 1 && std::fabs(d.t.said - 0.9f) < 0.01f && d.t.last);
    const int told = d.moves;
    d.run(3000, 0.9f);
    CHECK(d.moves == told && d.rests == 1);
    d.run(1000, 0);  // it falls shut
    d.run(1500, 0);
    CHECK(d.rests == 2 && std::fabs(d.t.said) < 0.02f);

    Door q;  // someone else's doing
    q.ours = false;
    q.run(1000, 0.9f);
    q.run(1000, 0.9f);
    CHECK(q.moves == 0 && q.rests == 0);
    q.ours = true;
    q.run(2000, 0.9f);
    CHECK(q.moves == 0);  // it stands open: nothing to tell

    Door s;  // ours goes where theirs is, and is not told back
    s.t.theirs(s.k, false, s.now);
    s.run(1000, 0.6f);
    s.t.theirs(s.k, true, s.now);
    s.run(1000, 0.8f);
    s.run(3000, 0.8f);
    CHECK(s.moves == 0 && s.rests == 0 && s.t.phase == Phase::Stands && !s.t.last);
    s.run(1000, 0);  // and then we shut it
    CHECK(s.moves > 0);
    s.t.theirs(s.k, false, s.now);  // the server says another moves it
    CHECK(s.t.phase == Phase::Theirs);

    const Params k;
    CHECK(ourDoing(k, false, false, 2, 5) && !ourDoing(k, false, false, 2, 1) && !ourDoing(k, false, false, 4, 1e9f));
    CHECK(ourDoing(k, true, false, 8, 1e9f));
    CHECK(ourDoing(k, false, true, 15, 10) && !ourDoing(k, false, true, 15, 2) && !ourDoing(k, false, true, 30, 1e9f));

    Swing w;
    const float hinge[3] = {10, 20, 3}, front[3] = {10, 22, 3}, behind[3] = {11, 18, 3}, beside[3] = {12, 20.1f, 3};
    CHECK(w.order(0.8f, front) == 0.8f);  // not known yet which way it faces: seen as it moves
    CHECK(w.wrong(0, 0.8f, -0.2f) && w.sent == -0.8f);
    CHECK(!w.wrong(0, 0.8f, 0.05f) && !w.wrong(0, 0.8f, 0.3f) && !w.wrong(-1, 0.8f, -0.5f) && !w.wrong(0, 0, -0.5f));
    w.shut(hinge, 0);
    CHECK(w.order(0.8f, front) == -0.8f && w.order(-0.8f, front) == 0.8f && w.order(0, front) == 0);
    CHECK(w.order(0.8f, behind) == 0.8f && w.order(0.8f, beside) == 0.8f);
    w.shut(hinge, 3.14159265f);
    CHECK(w.order(0.8f, front) == 0.8f && w.order(0.8f, behind) == -0.8f);

    std::printf("doors_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
