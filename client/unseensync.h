// A player or a vehicle a script hides or makes see-through: unseen.h has the node and the rules. Ours: SetEntityVisible,
// SetEntityAlpha and ResetEntityAlpha on our own ped or a vehicle our game runs (scripts.h looked), told while the game agrees.
// Theirs: the copy, and a player's weapons, name tag and map blip. Included by vimp.cpp after gearsync.h. Log: "unseen:" lines.
#pragma once

namespace unseensync {

struct Theirs {
    unseen::Look want;     // of a vehicle of ours too: how everyone has it
    uint16_t version = 0;  // a vehicle's, counted as FUEL's: a new owner's is newer than the last one's
    Entity ped{};          // the body the two below are of
    bool hid = false;
    uint8_t alpha = 255;
};
std::map<uint16_t, Theirs> g_theirs;
unseen::Cars g_cars;
unseen::Asked g_asked;
unseen::Look g_said;
bool g_off = false;
int g_lines = 0;

bool fault(const char* what) {
    g_off = true;
    logf("unseen: off for this session: %s failed (guarded)", what);
    return false;
}
bool readOurs(Entity me, bool& visible, int& alpha) {
    __try {
        visible = ENTITY::IS_ENTITY_VISIBLE(me) != 0;
        alpha = ENTITY::GET_ENTITY_ALPHA(me);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool show(Entity e, bool on) {
    __try {
        if ((ENTITY::IS_ENTITY_VISIBLE(e) != 0) != on) ENTITY::SET_ENTITY_VISIBLE(e, on ? TRUE : FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool fade(Entity p, uint8_t alpha) {
    __try {
        if (alpha == 255) ENTITY::RESET_ENTITY_ALPHA(p);
        else ENTITY::SET_ENTITY_ALPHA(p, alpha, FALSE);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

unseen::Key carKey(Entity e) { return {e.a, e.b}; }

// A script asked it of an entity, and the game has done it. visible: 0 or 1, -1 not said; alpha: 0 to 255, -1 not said.
void looked(Entity e, int visible, int alpha) {
    const Ped me = pedread::local_ped();
    if (me.valid() && me == e) {
        unseen::put(g_asked.of(pedId(me)), visible, alpha);
        return;
    }
    if (g_off || !e.valid() || !entity_view::exists(e) || !ENTITY::IS_ENTITY_A_VEHICLE(e)) return;
    unseen::Look now;
    for (const auto& [local, mv] : g_myVehicles)
        if (mv.net && mv.veh == e)
            if (auto t = g_theirs.find(mv.net); t != g_theirs.end()) now = t->second.want;
    g_cars.ask(carKey(e), now, visible, alpha);
}

// Each frame: the vehicles our game runs. What was asked of another's is dropped: its owner's game says how it is.
void stepCars() {
    if (g_cars.asked.empty()) return;
    for (auto& [local, mv] : g_myVehicles) {
        if (!mv.net || !g_cars.asked.count(carKey(mv.veh)) || !entity_view::exists(mv.veh)) continue;
        bool visible = true;
        int alpha = 255;
        if (!readOurs(mv.veh, visible, alpha)) {
            fault("reading a vehicle of ours");
            return;
        }
        Theirs& t = g_theirs[mv.net];
        if (!g_cars.tell(carKey(mv.veh), visible, alpha, t.want)) continue;
        t.ped = mv.veh, t.hid = t.want.hidden, t.alpha = t.want.alpha;
        Item it;
        it.kind = ITEM_NODE;
        it.net = mv.net;
        it.node = unseen::NODE_UNSEEN;
        it.version = ++t.version;
        it.data = unseen::write(t.want);
        g_relSend.push(it);
        if (++g_lines <= 60) logf("unseen: our vehicle %u is %s, alpha %d; told", mv.net, t.want.hidden ? "hidden" : "in view", t.want.alpha);
    }
    for (auto it = g_cars.asked.begin(); it != g_cars.asked.end();)
        it = entity_view::exists(Entity{it->first.first, it->first.second}) ? std::next(it) : g_cars.asked.erase(it);
}

// Each frame.
void step(Ped me) {
    if (g_off || g_myId < 0) return;
    stepCars();
    if (g_off) return;
    unseen::Look now;
    if (g_asked.any() && me.valid()) {
        bool visible = true;
        int alpha = 255;
        if (!readOurs(me, visible, alpha)) {
            fault("reading our ped");
            return;
        }
        now = g_asked.told(pedId(me), visible, alpha);
    }
    if (now == g_said) return;
    if (now.hidden != g_said.hidden && ++g_lines <= 60) logf("unseen: a script %s us; told", now.hidden ? "hid" : "showed");
    g_said = now;
    pushNode(static_cast<uint16_t>(g_myId), unseen::NODE_UNSEEN, unseen::write(now));
}

// An UNSEEN node from a player or of a vehicle. false: not one.
bool onNode(uint16_t from, uint8_t node, uint16_t version, const std::vector<uint8_t>& d) {
    if (node != unseen::NODE_UNSEEN) return false;
    unseen::Look l;
    if (unseen::read(d, l)) {
        Theirs& t = g_theirs[from];
        t.want = l;
        t.version = version;
    }
    return true;
}

bool hidden(uint16_t id) {
    auto it = g_theirs.find(id);
    return it != g_theirs.end() && it->second.want.hidden && !g_off;
}

// Each frame, after the copy was driven: nothing before it in the frame shows a hidden one for long enough to be drawn.
void apply(uint16_t id, Remote& rm) {
    auto it = g_theirs.find(id);
    if (g_off || it == g_theirs.end() || (rm.kind != ENTITY_PLAYER && rm.kind != ENTITY_VEHICLE) || id == kMirrorId || !entity_view::exists(rm.ped)) return;
    Theirs& t = it->second;
    const bool car = rm.kind == ENTITY_VEHICLE;
    if (car && !g_cars.asked.empty()) g_cars.asked.erase(carKey(rm.ped));
    if (!(t.ped == rm.ped)) t.ped = rm.ped, t.hid = false, t.alpha = 255;
    if (t.want.hidden || t.hid) {
        const bool first = t.want.hidden != t.hid, on = !t.want.hidden;
        t.hid = t.want.hidden;
        // One whose car is not here stays hidden for that (seatPed).
        if (!(on && rm.hiddenNoCar) && !show(rm.ped, on)) {
            fault("SET_ENTITY_VISIBLE");
            return;
        }
        for (int point : {0, gear::kBackPoints[0], gear::kBackPoints[1]}) {
            Entity o;
            if (!car && gearsync::weaponObject(rm.ped, o, point) && o.valid()) show(o, on);
        }
        if (first && ++g_lines <= 60) logf("unseen: %s %u (%s): its copy is %s", car ? "vehicle" : "player", id, rm.name.c_str(), on ? "shown" : "hidden");
    }
    if (t.want.alpha != t.alpha) {
        t.alpha = t.want.alpha;
        if (!fade(rm.ped, t.alpha)) fault("SET_ENTITY_ALPHA");
    }
}

void forget(uint16_t id) { g_theirs.erase(id); }

// After WELCOME: what we say starts over with the new server.
void hello() {
    g_theirs.clear();
    g_said = unseen::Look{};
}

}  // namespace unseensync
