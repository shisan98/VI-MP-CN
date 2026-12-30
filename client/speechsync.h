// The lines peds say, heard in the other games (W11, N11): speech.h has the rules, speech_test.exe checks them. Ours:
// what our ped says (speechlog.h tells us) and what the people we share say goes out as an EVENT_SPEECH. Theirs: the
// copy says a line of the same context when its timeline gets there. A copy that is already saying something is left
// alone: its own game had it speak (a grunt at the jump it was told to do).
// Only what the game picks by itself (ambient speech) is told: a mission's lines are not.
// The log ("speech:"): the first lines each way, a summary a minute, and a native that faults.
#pragma once

namespace speechsync {

struct State {
    bool broken = false;
    speech::Gap own, people;
    uint32_t sentOwn = 0, sentPeople = 0, held = 0, played = 0, refused = 0, busy = 0, tooFar = 0, tooLate = 0;
    int logged = 0;
    uint64_t sumAt = 0;
} g;

void broke(const char* what) {
    if (g.broken) return;
    g.broken = true;
    logf("speech: %s faulted (guarded): lines are not shared", what);
}

// The context a ped says now, 0 for none or for a mission's. false: faulted.
bool reads(Ped p, uint32_t& context) {
    __try {
        context = vimp::gamehost::ped::speech_context({p.a, p.b});
        if (context && !vimp::gamehost::ped::ambient_speech({p.a, p.b})) context = 0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool says(Ped p, uint32_t context, bool& did) {
    __try {
        did = vimp::gamehost::ped::say({p.a, p.b}, speech::unfinished(context));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

void send(uint16_t net, uint32_t context, uint64_t now) {
    Item it;
    it.kind = ITEM_EVENT;
    it.net = net;
    it.t = sharedNow(now);
    it.event = speech::EVENT_SPEECH;
    it.data = speech::encode(context);
    g_relSend.push(it);
}

// Our ped begins a line.
void said(uint32_t context, bool ambient, uint64_t now) {
    if (g.broken || !ambient || g_myId < 0) return;
    if (!g.own.take(now, speech::kOwnGapMs)) {
        ++g.held;
        return;
    }
    send(static_cast<uint16_t>(g_myId), context, now);
    ++g.sentOwn;
}

// One of the people we share, each time its pose is read.
void person(uint16_t net, Ped p, speech::Watch& w, uint64_t now) {
    if (g.broken) return;
    uint32_t context = 0;
    if (!reads(p, context)) return broke("reading a person's line");
    if (!w.begins(context)) return;
    if (!g.people.take(now, speech::kPeopleGapMs)) {
        ++g.held;
        return;
    }
    send(net, context, now);
    ++g.sentPeople;
}

// An EVENT_SPEECH whose moment has come on the copy's timeline.
void play(uint16_t net, Remote& rm, const std::vector<uint8_t>& data, uint32_t lateMs) {
    const uint32_t context = speech::decode(data);
    if (g.broken || !context || !rm.ped.valid() || !ENTITY::DOES_ENTITY_EXIST(rm.ped) || ENTITY::IS_ENTITY_DEAD(rm.ped)) return;
    if (lateMs > speech::kLateMs) {
        ++g.tooLate;
        return;
    }
    const auto me = vimp::gamehost::ped::local_ped();
    const Vector3 at = ENTITY::GET_ENTITY_COORDS(rm.ped, FALSE), us = ENTITY::GET_ENTITY_COORDS(Ped{me.first, me.second}, FALSE);
    const float x = at.x - us.x, y = at.y - us.y, z = at.z - us.z;
    if (x * x + y * y + z * z > speech::kHeardM * speech::kHeardM) {
        ++g.tooFar;
        return;
    }
    uint32_t already = 0;
    bool did = false;
    if (!reads(rm.ped, already)) return broke("reading a copy's line");
    if (already) {
        ++g.busy;
        return;
    }
    if (!says(rm.ped, context, did)) return broke("having a copy speak");
    ++(did ? g.played : g.refused);
    if (g.logged < 40) {
        ++g.logged;
        logf("speech: %s %u says context 0x%08X%s", rm.kind == ENTITY_PLAYER ? "player" : "person", net, context,
             did ? "" : ": the game had no line of it for its voice");
    }
}

void step(uint64_t now) {
    if (!g.sumAt) g.sumAt = now;
    if (now - g.sumAt < 60000) return;
    g.sumAt = now;
    if (g.sentOwn || g.sentPeople || g.played || g.refused || g.busy || g.tooFar || g.tooLate)
        logf("speech: this minute told %u of ours and %u of our people's (%u too close together); copies said %u, had no line %u, "
             "were speaking %u, too far %u, too late %u",
             g.sentOwn, g.sentPeople, g.held, g.played, g.refused, g.busy, g.tooFar, g.tooLate);
    g.sentOwn = g.sentPeople = g.held = g.played = g.refused = g.busy = g.tooFar = g.tooLate = 0;
}

}  // namespace speechsync
