// gear_test: what a player carries and does with their hands, between games (gear.h: the loadout, gadget use and
// pointing), no game. See gear.h for where the steps come from.
#include <cstdio>

#include "gear.h"

namespace {

int fails = 0;
void check(bool ok, const char* what) {
    printf("%s %s\n", ok ? "  ok  " : "  FAIL", what);
    if (!ok) ++fails;
}

float f32At(const uint8_t* b, size_t off) {
    float v;
    std::memcpy(&v, b + off, 4);
    return v;
}
uint32_t u32At(const uint8_t* b, size_t off) {
    uint32_t v;
    std::memcpy(&v, b + off, 4);
    return v;
}

}  // namespace

int main() {
    using namespace gear;

    // ---- loadout ----
    check(canonical({30, 10, 20, 10, 0}) == std::vector<uint32_t>({10, 20, 30}), "a loadout is sorted, without repeats or zero");
    {
        std::vector<uint32_t> many;
        for (uint32_t i = 1; i <= 60; ++i) many.push_back(i);
        check(canonical(many).size() == kMaxLoadout, "capped at 48 (one node)");
        std::vector<uint8_t> d = writeLoadout(many);
        check(d.size() == 4 + 48 * 4 && d.size() <= 200, "fits a node (200 bytes)");
        std::vector<uint32_t> back;
        check(readLoadout(d, back) && back == canonical(many), "read back as sent");
        std::vector<uint8_t> empty = writeLoadout({});
        check(readLoadout(empty, back) && back.empty(), "carrying nothing is a loadout");
        check(!readLoadout({2, 0, 0, 0}, back) && !readLoadout({1, 3, 0, 0, 1, 2, 3}, back), "another format or a short node is refused");
    }
    {
        Sender s;
        std::vector<uint32_t> a = {20, 10};
        check(s.due(0) && s.read(0, &a), "the first read is sent");
        check(!s.due(1000) && s.due(2000), "read every 2 s");
        std::vector<uint32_t> b = {10, 20};
        check(!s.read(2000, &b), "the same set in another order is not sent again");
        std::vector<uint32_t> c = {10};
        check(s.read(4000, &c) && s.last == c, "one put down: sent");
        check(!s.read(6000, nullptr), "unreadable: nothing sent");
        s.reset();
        check(s.read(6000, &c), "sent again in a new session");
    }
    {
        Stow st;
        std::vector<bool> have(3, false);
        auto has = [&](size_t i) { return static_cast<bool>(have[i]); };
        size_t which = 99;
        check(st.step(0, has, &which) == Stow::NONE, "nothing known yet: nothing to do");
        check(st.set({7, 8, 9}), "a loadout came");
        st.copyIs(1);
        check(st.step(0, has, &which) == Stow::GIVE && which == 0, "the first weapon the copy lacks is given");
        check(st.step(100, has, &which) == Stow::NONE, "one give every 200 ms");
        have[0] = true;
        check(st.step(200, has, &which) == Stow::GIVE && which == 1, "then the next");
        have[1] = true;
        check(st.step(400, has, &which) == Stow::GIVE && which == 2, "and the next");
        // The third never shows up: given 3 times in all, then given up on.
        check(st.step(600, has, &which) == Stow::GIVE && which == 2, "a weapon that did not show up is given again");
        check(st.step(800, has, &which) == Stow::GIVE && which == 2, "up to 3 times");
        check(st.step(1000, has, &which) == Stow::NONE, "then the body waits for the last give to settle");
        check(st.step(2600, has, &which) == Stow::BODY, "the body points are shown 1.5 s after the last give");
        check(st.step(2900, has, &which) == Stow::DONE && st.failed() == 1, "done, one weapon given up on");
        check(st.step(3200, has, &which) == Stow::NONE, "nothing more for this loadout and copy");
        check(!st.set({9, 8, 7}), "the same loadout again changes nothing");
        st.copyIs(2);
        have.assign(3, true);
        check(st.step(3400, has, &which) == Stow::BODY, "a copy made again that has them all: the body only");
        check(st.step(3600, has, &which) == Stow::DONE, "and done");
        have.assign(4, false);
        check(st.set({7, 8, 9, 10}), "a new loadout");
        have[0] = have[1] = have[2] = true;
        check(st.step(3800, has, &which) == Stow::GIVE && which == 3, "only what the copy lacks is given");
    }

    // ---- gadgets ----
    check(isGadget(kRod) && isGadget(kBinoculars) && isGadget(kFlashlight) && !isGadget(0x362C337Eu), "the three gadgets");
    check(joaat("weaponspec_sports_fishingrod_default") == kRod && joaat("weaponspec_tool_binoculars_hightech") == kBinoculars &&
              joaat("weaponspec_tool_flashlight_default") == kFlashlight,
          "their item hashes are joaat of their WEAPONSPEC names, as the WEAPON node has them");
    {
        Use u{kFlashlight, true, 0x45F9C754u};
        Use back;
        check(readGadget(writeGadget(u), back) && back == u, "the GADGET node read back as sent");
        check(sendable(Use{0x362C337Eu, true, 5}) == Use{0x362C337Eu, true, 0}, "a gun goes with its light");
        check(sendable(Use{0, true, 5}) == Use{}, "empty hands send nothing");
        check(!sendable(Use{kRod, true, 5}).light && sendable(Use{kRod, true, 5}).itemState == 5, "a rod has no light");
    }
    {
        Copy c;
        c.set(Use{kFlashlight, true, 0}, 0);
        check(c.lightToSet(0) == -1, "no weapon object yet (still drawing)");
        check(c.lightToSet(5) == 1, "lit on the object in hand");
        c.lightSet(5, true);
        check(c.lightToSet(5) == -1, "set already");
        check(c.lightToSet(6) == 1, "a new object after a draw: set again");
        c.lightSet(6, true);
        c.set(Use{kFlashlight, false, 0}, 0);
        check(c.lightToSet(6) == 0, "turned off once");
        c.lightSet(6, false);
        check(c.lightToSet(6) == -1, "and left");
        Copy dark;
        dark.set(Use{kFlashlight, false, 0}, 0);
        check(dark.lightToSet(7) == -1, "never lit: nothing to turn off");
        c.set(Use{kFlashlight, true, 0}, 0);
        c.lightSet(6, true);
        check(c.drifted(6, 0), "turned back by the game: set again");
        check(!c.drifted(6, 1) && !c.drifted(6, -1), "as wished, or unread");
        check(!c.drifted(8, 0), "another object: a first set, not a drift");
        Copy bin;
        bin.set(Use{kBinoculars, true, 0}, 0);
        check(bin.lightToSet(7) == -1 && bin.gunLight(1) == -1, "binoculars have no light");
        Copy gun;
        gun.set(Use{0x362C337Eu, false, 0}, 0);
        gun.checked = 1000;
        check(gun.due(1001), "a gun's is looked at every frame");
        check(gun.gunLight(1) == 0, "its player's laser is off and the copy's was made lit: put out");
        check(gun.gunLight(0) == -1 && gun.gunLight(-1) == -1, "dark, without one, or unread: left");
        gun.set(Use{0x362C337Eu, true, 0}, 0);
        check(gun.gunLight(0) == 1 && gun.gunLight(1) == -1, "lit with its player's");
        Copy old;
        old.set(Use{}, 0);
        check(old.gunLight(1) == -1, "an older client says nothing of its gun: left as it is");
    }
    {
        Copy c;
        c.set(Use{kRod, false, 0}, 0);
        check(!c.itemPending(0), "no state wanted");
        c.set(Use{kRod, false, 0x4C217567u}, 0);
        check(c.itemPending(1000), "a state to set");
        check(!c.itemPending(kItemTryMs), "given up until it changes");
        c.set(Use{kRod, false, 0x45F9C754u}, kItemTryMs);
        check(c.itemPending(kItemTryMs), "a new one is tried");
        c.itemApplied = 0x45F9C754u;
        check(!c.itemPending(kItemTryMs), "applied");
    }

    // ---- pointing ----
    {
        uint8_t b[kPointBlock];
        pointParams(b, 0x6CEC3DA5u, 0x12345678u);
        check(u32At(b, 0x08) == 0x6CEC3DA5u && u32At(b, 0x0C) == 0x12345678u, "dictionary and clip");
        check(f32At(b, 0x10) == kPointHoldPhase && f32At(b, 0x14) == 0.0f && f32At(b, 0x18) == 1.0f, "held at the arm-out frame");
        check(u32At(b, 0x1C) == kUpperBody, "upper body filter");
        check(f32At(b, 0x20) == 0.15f && f32At(b, 0x24) == 0.125f, "blends in seconds");
        check(u32At(b, 0x28) == 0xFFFFFFFFu && b[0x38] == 0 && b[0x40] == 1, "no end, not looped, a secondary task (the legs keep walking)");
        uint64_t v;
        std::memcpy(&v, b + 0x48, 8);
        check(v == (1ull << 15) && f32At(b, 0x50) == -1.0f && b[0x89] == 1, "the rest as the scripts fill it, a held pose");
    }
    check(joaat(pointClip(kJason, true).dict) == 0x6CEC3DA5u && joaat(pointClip(kLucia, false).dict) == 0xB3396858u,
          "the story characters' dictionaries, as the scripts have them");
    check(joaat("upperbody_filter") == kUpperBody, "the filter's hash");
    check(std::strcmp(pointClip(1, true).clip, "m_pos_point_frontmid_r_001") == 0 &&
              std::strcmp(pointClip(1, false).clip, "f_cheer_point_fronthigh_r_001") == 0,
          "anyone else: the common male or female gesture");
    {
        float at[3] = {1, 2, 3}, back[3] = {};
        bool on = false;
        check(readPoint(writePoint(true, at), on, back) && on && back[2] == 3, "the POINT node read back as sent");
        check(readPoint(writePoint(false, at), on, back) && !on && writePoint(false, at).size() == 1, "a stop is one byte");
        check(!readPoint({1, 0}, on, back), "a short node is refused");
    }
    {
        PointSender s;
        float a[3] = {0, 0, 0}, b[3] = {0.2f, 0, 0}, c[3] = {1, 0, 0};
        check(!s.due(false, a, 0), "not pointing: nothing to send");
        check(s.due(true, a, 0), "a start at once");
        s.sent(true, a, 0);
        check(!s.due(true, c, 100), "the spot at most every 200 ms");
        check(!s.due(true, b, 300), "and only when it moved 0.5 m");
        check(s.due(true, c, 300), "moved: sent");
        s.sent(true, c, 300);
        check(s.due(false, c, 310), "a stop at once");
    }
    {
        Pointing p;
        check(p.step(0, 1, false) == Pointing::NONE, "not pointing: nothing");
        p.on = true;
        check(p.step(0, 1, false) == Pointing::REQUEST, "the gesture's dictionary is asked for");
        check(p.step(100, 1, false) == Pointing::NONE, "waited for");
        check(p.step(300, 1, true) == Pointing::PLAY && p.started, "played once it is in");
        check(p.step(400, 1, true) == Pointing::NONE, "looked at every 250 ms");
        check(p.step(600, 1, true) == Pointing::REPLAY_CHECK, "then checked (played again if it stopped)");
        check(p.step(700, 2, true) == Pointing::REQUEST, "a copy made again: asked again");
        p.on = false;
        check(p.step(800, 2, true) == Pointing::NONE, "stopped before it started: nothing to stop");
        p.on = true;
        p.step(900, 2, true);
        p.step(1200, 2, true);
        p.on = false;
        check(p.step(1300, 2, true) == Pointing::STOP, "a started gesture is stopped");
        Pointing q;
        q.on = true;
        q.step(0, 1, false);
        check(q.step(kPointLoadMs + 1, 1, false) == Pointing::GIVE_UP && !q.on, "a dictionary that never loads is given up");
    }

    {
        // Carried weapons on a copy's body: the rifle just put away goes first, the one in hand never.
        Body b;
        check(!b.due(5000), "a copy never looked at: nothing to put");
        b.holds(7, 0xA1, 0);
        check(!b.due(999) && b.due(1000) && !b.due(1400) && b.due(1500), "looked at 1 s after its hand changed, then every 0.5 s");
        check(b.order({0xA1, 0xB2}) == std::vector<uint32_t>{0xB2}, "the weapon in its hand is not put on its body");
        b.holds(7, 0, 2000);
        check(!b.due(2900) && b.due(3000), "putting it away starts over");
        check((b.order({0x01, 0xA1, 0xB2}) == std::vector<uint32_t>{0xA1, 0x01, 0xB2}), "what it held last gets its place first");
        check(b.mayTry(0xA1) && b.mayTry(0xA1) && b.mayTry(0xA1) && !b.mayTry(0xA1), "tried 3 times, then left");
        check(b.mayTry(0xB2), "another one has its own tries");
        b.holds(7, 0xB2, 4000);
        check(b.mayTry(0xA1), "its hand changed: tried again");
        b.holds(8, 0, 5000);
        check(b.last == 0 && b.order({0xB2}).size() == 1, "a new copy held nothing before");
        check(b.drawnDue(5000) && !b.drawnDue(5000 + kDrawnLookMs - 1) && b.drawnDue(5000 + kDrawnLookMs), "whether it is drawn: every 100 ms, with no wait");
        for (int p : kBackPoints) check(objectPoint(p), "the back's points can hold an object");
        check(objectPoint(9) && objectPoint(2) && !objectPoint(0) && !objectPoint(1) && !objectPoint(-1) && !objectPoint(14), "hands and points with no object are not the body");
    }

    printf("%s\n", fails ? "FAILED" : "all ok");
    return fails ? 1 : 0;
}
