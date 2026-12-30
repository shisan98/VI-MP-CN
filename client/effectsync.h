// Particle effects a resource starts (W3): effects.h has the wire and the rules. Ours: scriptEffect
// (StartParticleFx..., StartNetworkedParticleFx...) starts it in this game and, when it is for everyone, tells the others:
// one that plays once at once, the looped ones for as long as the game has them going, looked at ten times a second (a
// script ends them with the game's own natives). Theirs: started here once their asset has loaded, on our copy of what they
// are on, again when that copy is another one. Included by vimp.cpp. Log: "effects:" lines.
// The natives, as this build's exe has them (each read in it): gamehost/effects.cpp. An asset, or an effect in it, the
// game does not have is looked up and not found, nothing more; a start with no asset loaded does nothing.
#pragma once
#include "gamehost/effects.h"

namespace effectsync {

using effects::Effect;
namespace gh = vimp::gamehost;

struct Ours {  // a looped one a resource of ours started
    int handle = 0;
    std::string resource;
    Entity on{};
    bool attached = false, shared = false;
    effects::Looped l;
};
struct Late {  // one of theirs that plays once and waits for its asset
    Effect e;
    uint64_t until = 0;
};
std::vector<Ours> g_ours;
std::vector<uint8_t> g_said;
std::map<uint16_t, std::vector<effects::Copy>> g_theirs;
std::map<int, Entity> g_startedOn;  // what each of theirs was started on, by its handle
std::vector<Late> g_late;
effects::Allowance g_allowance, g_shown;
uint8_t g_number = 0;
uint64_t g_nextAt = 0;
int g_lines = 0;
bool g_broken = false;

template <class List, class Over>
void drop(List& list, Over over) { list.erase(std::remove_if(list.begin(), list.end(), over), list.end()); }
void fault(const char* what) {
    if (!g_broken) logf("effects: %s faulted (guarded): no more effects of scripts in this game", what);
    g_broken = true;
}
bool loaded(uint32_t asset) {
    __try { return gh::effect_asset_loaded(asset); } __except (EXCEPTION_EXECUTE_HANDLER) { fault("asking for an asset"); return false; }
}
void request(uint32_t asset) {
    __try { gh::request_effect_asset(asset); } __except (EXCEPTION_EXECUTE_HANDLER) { fault("loading an asset"); }
}
bool alive(int handle) {
    __try { return gh::effect_alive(handle); } __except (EXCEPTION_EXECUTE_HANDLER) { fault("looking at an effect"); return false; }
}
void stop(int handle) {
    __try { gh::stop_effect(handle); } __except (EXCEPTION_EXECUTE_HANDLER) { fault("ending an effect"); }
}
// `on` valid: attached to it. The handle of a looped one, 0: the game did not start it.
int begin(const gh::EffectStart& s, bool looped) {
    __try {
        if (!looped) return gh::start_effect(s), 0;
        const int h = gh::start_looped_effect(s);
        return h && gh::effect_alive(h) ? h : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { fault("starting an effect"); return 0; }
}
int start(const Effect& e, const Entity* on, bool looped) {
    gh::EffectStart s;
    s.asset = e.asset, s.name = e.name, s.bone = e.bone, s.scale = e.scale;
    s.attached = on != nullptr;
    if (on) s.on = entity_view::ref(*on);
    std::memcpy(s.at, e.at, sizeof s.at);
    std::memcpy(s.turn, e.turn, sizeof s.turn);
    for (int i = 0; i < 3; ++i) s.flip[i] = (e.axes >> i & 1) != 0;
    return begin(s, looped);
}
uint16_t netOf(const Entity& e) {
    for (const auto& n : networkedEntities())
        if (n.entity == e) return static_cast<uint16_t>(n.net);
    return 0;
}

// Each frame: which of ours are still going, and the others' here.
void step(uint64_t now) {
    if (now < g_nextAt || g_broken) return;
    g_nextAt = now + effects::kLookMs;
    drop(g_ours, [](const Ours& o) { return !alive(o.handle); });
    if (g_myId >= 0) {
        std::vector<effects::Looped> all;
        for (const Ours& o : g_ours) {
            if (!o.shared) continue;
            effects::Looped l = o.l;
            if (o.attached && !(l.e.on = netOf(o.on))) continue;  // on something only this game has
            all.push_back(l);
        }
        std::vector<uint8_t> d = effects::writeAll(all);
        if (d != g_said) {
            g_said = d;
            pushNode(static_cast<uint16_t>(g_myId), effects::NODE_EFFECTS, d);
            if (++g_lines <= 60) logf("effects: we have %zu looped ones going for everyone; sent", d.size() / (1 + effects::kSize));
        }
    }
    if (g_theirs.empty() && g_late.empty()) return;
    std::map<uint16_t, Entity> here;
    for (const auto& n : networkedEntities()) here[static_cast<uint16_t>(n.net)] = n.entity;
    for (auto& [id, copies] : g_theirs) {
        for (effects::Copy& c : copies) {
            const Effect& e = c.want.e;
            const auto on = e.on ? here.find(e.on) : here.end();
            effects::In in;
            in.here = !e.on || on != here.end();
            in.same = !e.on || (in.here && g_startedOn[c.handle] == on->second);
            in.loaded = loaded(e.asset);
            in.alive = c.handle && alive(c.handle);
            const int had = c.handle;
            const effects::Do what = c.step(in, now);
            if (had && !c.handle) g_startedOn.erase(had);
            if (what == effects::Do::Ask) request(e.asset);
            if (what == effects::Do::Stop) {
                stop(had);
                g_startedOn.erase(had);
                c.handle = 0;
            }
            if (what != effects::Do::Start) continue;
            const int h = start(e, e.on ? &on->second : nullptr, true);
            c.started(h, now);
            if (h && e.on) g_startedOn[h] = on->second;
            if (++g_lines <= 60) logf("effects: player %u's 0x%08X/0x%08X %s", id, e.asset, e.name, h ? "started" : "did not start");
        }
    }
    drop(g_late, [&](const Late& w) {
        if (now >= w.until) return true;
        if (!loaded(w.e.asset)) return false;
        const auto on = w.e.on ? here.find(w.e.on) : here.end();
        if (!w.e.on || on != here.end()) start(w.e, w.e.on ? &on->second : nullptr, false);
        return true;
    });
}

// A resource starts one. The handle of a looped one, 1 for one that plays once; 0 and why.
int script(const std::string& resource, const scripts::Env::EffectAsk& a, const char** why) {
    *why = nullptr;
    Effect e;
    e.asset = a.asset, e.name = a.name, e.bone = static_cast<int16_t>(a.attached ? std::clamp(a.bone, -1, 32767) : -1);
    std::memcpy(e.at, a.at, sizeof e.at);
    std::memcpy(e.turn, a.turn, sizeof e.turn);
    e.scale = a.scale, e.axes = a.axes;
    if (g_broken) *why = "not available";
    else if (!e.ok()) *why = "a number the game cannot take";
    else if (!loaded(e.asset)) *why = "the asset is not loaded";
    else if (a.attached && !entity_view::exists(a.on)) *why = "the entity is gone";
    if (*why) return 0;
    const int h = start(e, a.attached ? &a.on : nullptr, a.looped);
    if (g_broken || (a.looped && !h)) {
        *why = "the game did not start it";
        return 0;
    }
    const uint64_t now = nowMs();
    if (a.looped) {
        Ours o;
        o.handle = h, o.resource = resource, o.on = a.on, o.attached = a.attached, o.shared = a.shared;
        o.l.number = ++g_number, o.l.e = e;
        g_ours.push_back(o);
        g_nextAt = 0;
        return h;
    }
    if (a.shared && g_myId >= 0 && (!a.attached || (e.on = netOf(a.on))) && g_allowance.take(now)) {
        std::vector<uint8_t> d;
        effects::write(d, e);
        pushEvent(effects::EVENT_EFFECT, d, now);
    }
    return 1;
}
void resourceStopped(const std::string& name) {
    for (const Ours& o : g_ours)
        if (o.resource == name && alive(o.handle)) stop(o.handle);
    drop(g_ours, [&](const Ours& o) { return o.resource == name; });
}

void end(const std::vector<int>& handles) {
    for (int h : handles) {
        if (alive(h)) stop(h);
        g_startedOn.erase(h);
    }
}
// An EFFECTS node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != effects::NODE_EFFECTS) return false;
    end(effects::heard(g_theirs[from], effects::readAll(d)));
    if (g_theirs[from].empty()) g_theirs.erase(from);
    return true;
}
// EVENT_EFFECT: shown at once, or as soon as its asset is here.
void onEvent(const std::vector<uint8_t>& d, uint64_t now) {
    Effect e;
    if (g_broken || !effects::read(d.data(), d.size(), e) || g_late.size() >= effects::kWaiting || !g_shown.take(now)) return;
    if (!loaded(e.asset)) request(e.asset);
    g_late.push_back({e, now + effects::kLateMs});
    g_nextAt = 0;
}
void forget(uint16_t id) {
    auto it = g_theirs.find(id);
    if (it == g_theirs.end()) return;
    end(effects::heard(it->second, {}));
    g_theirs.erase(it);
}
// After WELCOME, and when the player leaves: theirs end, ours are said again.
void hello() {
    while (!g_theirs.empty()) forget(g_theirs.begin()->first);
    g_late.clear();
    g_said.clear();
}

}  // namespace effectsync
