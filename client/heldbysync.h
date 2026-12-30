// A player a script attached to someone or something (I4): heldby.h has the node and the rules. Ours: what a script last
// attached our ped to (scripts.cpp tells us), told while the game still has it there. Theirs: while a player is held,
// their copy is attached here to our copy of what holds them (or to us), plays what a script plays on them, and takes no
// walk order; it is let go when they are, or when what holds them is not in this game. Included by vimp.cpp, after
// ridesync.h. Log: "held:" lines.
#pragma once
#include "heldby.h"
#include "gamehost/entities.h"

namespace heldbysync {

using heldby::Held;

Entity g_holder{};  // what a script last attached our ped to, and how
Ped g_heldPed{};
Held g_how;
heldby::Ours g_ours;
uint64_t g_lookAt = 0;
bool g_broken = false;
int g_lines = 0;

struct Copy {
    Held want;
    Ped ped{};  // the copy as attached here, to what and how (to.valid(): it is)
    Entity to{};
    Held shown;
    uint64_t checkAt = 0, tryAt = 0;
};
std::map<uint16_t, Copy> g_copies;

using entity_view::ref;
bool isOn(const Entity& a, const Entity& b) {
    __try {
        return vimp::gamehost::entity_attached_to(ref(a), ref(b)) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool putOn(const Entity& a, const Entity& b, const Held& h) {
    __try {
        vimp::gamehost::AttachPlace at{};
        std::memcpy(at.offset, h.off, sizeof at.offset);
        std::memcpy(at.rotation, h.rot, sizeof at.rotation);
        at.bone = h.bone;
        at.bits = static_cast<uint8_t>(h.bits & ~heldby::kSolid);  // it would push who carries it
        at.order = h.order;
        vimp::gamehost::attach_entity(ref(a), ref(b), at);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool takeOff(const Entity& a) {
    __try {
        vimp::gamehost::detach_entity(ref(a));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void fault(const char* what) {
    if (!g_broken) logf("held: %s faulted (guarded): players a script attaches are shown as before", what);
    g_broken = true;
}

// A script attached something (scripts.cpp, after the game did it).
void attached(const scripts::Env::Attach& a) {
    const Ped me = pedread::local_ped();
    if (!me.valid() || !(a.what == me)) return;
    g_heldPed = me;
    g_holder = a.to;
    g_how = Held{};
    g_how.bone = a.bone;
    std::memcpy(g_how.off, a.off, sizeof a.off);
    std::memcpy(g_how.rot, a.rot, sizeof a.rot);
    g_how.bits = a.bits;
    g_how.order = static_cast<uint8_t>(a.order);
}

void stepOurs(const Ped& me, uint64_t now) {
    if (now - g_lookAt < heldby::kLookMs) return;
    g_lookAt = now;
    Held h;
    if (g_holder.valid()) {
        if (g_heldPed == me && entity_view::exists(g_holder) && isOn(me, g_holder)) {
            h = g_how;
            for (const auto& n : networkedEntities())
                if (n.entity == g_holder) h.net = static_cast<uint16_t>(n.net);
        } else {
            g_holder = Entity{};
        }
    }
    if (!g_ours.step(h)) return;
    pushNode(static_cast<uint16_t>(g_myId), heldby::NODE_HELD, heldby::write(g_ours.said));
    if (++g_lines <= 60) logf(g_ours.said.net ? "held: a script attached us to %u; sent" : "held: we are let go; sent", g_ours.said.net);
}

void letGo(uint16_t id, Copy& c) {
    if (!c.to.valid()) return;
    if (entity_view::exists(c.ped) && entity_view::exists(c.to) && isOn(c.ped, c.to) && !takeOff(c.ped)) fault("letting a copy go");
    c.to = Entity{};
    c.ped = Ped{};
    auto f = g_remotes.find(id);
    if (f == g_remotes.end()) return;
    Remote& rm = f->second;  // its walking orders are worked out again
    if (rm.stance == 10) rm.stance = 0;
    rm.follow.lastIssued = 0;
    rm.follow.lastTask = 0;
    rm.follow.standing = false;
    rm.psAt = 0;
    if (++g_lines <= 60) logf("held: player %u (%s) is let go", id, rm.name.c_str());
}

// Before the copy of player `id` is told to walk: whether what holds it takes it along instead.
bool follow(uint16_t id, Remote& rm, uint64_t now) {
    auto it = g_copies.find(id);
    if (it == g_copies.end()) return false;
    Copy& c = it->second;
    Entity to{};
    if (c.want.net && !rm.vehNet && !g_broken) {
        for (const auto& e : networkedEntities())
            if (e.net == c.want.net) to = e.entity;
        if (to.valid()) {
            std::map<uint16_t, uint16_t> on;
            for (const auto& [who, o] : g_copies) on[who] = o.want.net;
            if (g_myId >= 0) on[static_cast<uint16_t>(g_myId)] = g_ours.said.net;
            if (heldby::rings(on, id, c.want.net) || isOn(to, rm.ped)) to = Entity{};
        }
    }
    if (!to.valid()) {
        letGo(id, c);
        return false;
    }
    const bool same = c.to == to && c.ped == rm.ped && c.shown == c.want;
    if (!same || now >= c.checkAt) {
        c.checkAt = now + heldby::kCheckMs;
        if (!same || !isOn(rm.ped, to)) {
            if (now < c.tryAt) return false;
            const bool fresh = !(c.to == to) || !(c.ped == rm.ped);
            if (fresh) {
                letGo(id, c);
                ridesync::leave(id);
                if (rm.stance != 10) {  // its walk, or what it did there; a clip of a script goes on
                    TASK::CLEAR_PED_TASKS(rm.ped, FALSE, FALSE);
                    rm.stance = 0;
                    rm.upAt = 0;
                }
            }
            if (!putOn(rm.ped, to, c.want)) {
                fault("attaching a copy");
                return false;
            }
            if (!isOn(rm.ped, to)) {
                c.tryAt = now + heldby::kTryMs;
                letGo(id, c);
                if (++g_lines <= 60) logf("held: player %u (%s) could not be put on %u", id, rm.name.c_str(), c.want.net);
                return false;
            }
            c.to = to;
            c.ped = rm.ped;
            c.shown = c.want;
            if (fresh && ++g_lines <= 60) logf("held: player %u (%s) is on %u (bone %d)", id, rm.name.c_str(), c.want.net, c.want.bone);
        }
    }
    // What a script plays on it: a carried player's pose is mostly that. As stanceRemote does it for one on foot.
    const bool orders = !rm.dead && pedOrdersOk(rm.ped);
    emotesync::upper(id, rm, orders, now);
    if (rm.stance == 10 || (rm.stance == 0 && !emotesync::isUpper(id))) {
        const emote::Do what = emotesync::copy(id, rm, rm.stance == 10, orders, orders, now);
        if (what == emote::Do::Play) rm.stance = 10;
        if (what == emote::Do::Stop || what == emote::Do::Over) rm.stance = 0;
    }
    return true;
}

// Each frame.
void step(const Ped& me, uint64_t now) {
    if (g_myId >= 0 && me.valid()) stepOurs(me, now);
    for (auto it = g_copies.begin(); it != g_copies.end();) {  // let go, gone or dead: also when nothing drives the copy
        auto f = g_remotes.find(it->first);
        const bool gone = f == g_remotes.end();
        if (gone || !it->second.want.net || f->second.dead) letGo(it->first, it->second);
        it = gone || !it->second.want.net ? g_copies.erase(it) : std::next(it);
    }
}

// A HELD node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != heldby::NODE_HELD) return false;
    Held h;
    heldby::read(d, h);  // one it cannot read holds nothing
    g_copies[from].want = h;
    return true;
}

// After WELCOME: what holds us is told to the new server.
void hello() {
    g_ours = heldby::Ours{};
    for (auto& [id, c] : g_copies) letGo(id, c);
    g_copies.clear();
}

}  // namespace heldbysync
