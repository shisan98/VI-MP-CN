// An animation a resource plays on its player (L9): emote.h has the node and the rules. Ours: scriptPedAnim (TaskPlayAnim)
// starts it; ten times a second, whether our ped still plays it (it ended, ClearPedTasks, StopAnimTask, a fall). Theirs:
// a stance of the copy (animsync.h stanceRemote, stance 10): no walk order while it plays. Included by vimp.cpp. Log:
// "emote:" lines.
// The natives, as this build's exe has them (each read in it): PLAY_ENTITY_SCRIPTED_ANIM copies its parameters into a task
// of its own; DOES_ANIM_DICT_EXIST looks a hash up in the game's list, so any value may be asked.
#pragma once

namespace emotesync {

constexpr uint64_t kDictExists = 0xF280EAF2AC80BB34ull;

emote::Mine g_mine;
emote::Clip g_said;
uint64_t g_nextAt = 0;
std::map<uint16_t, emote::Theirs> g_theirs;
int g_lines = 0;

bool dictExists(uint32_t dict) {
    __try { return vh::invoke<BOOL>(kDictExists, dict) != 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool playOn(Ped p, uint32_t dict, uint32_t clip, int ms) {
    alignas(16) static uint8_t block[scriptpeds::kAnimBlock];
    scriptpeds::animParams(block, dict, clip, ms);
    return gearsync::playScripted(p, block);
}
bool able(Ped me) {
    return me.valid() && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) && !PED::IS_PED_RAGDOLL(me);
}

// TaskPlayAnim on our own ped; null: asked, else why not.
const char* play(Ped me, uint32_t dict, uint32_t clip, int durationMs) {
    if (!able(me)) return "you are dead, down or in a vehicle";
    if (!gearsync::dictLoaded(dict)) return "the dictionary is not loaded";
    if (!playOn(me, dict, clip, durationMs)) return "the game failed";
    const uint64_t now = nowMs();
    emote::Clip c;
    c.dict = dict, c.clip = clip, c.at = sharedNow(now), c.ms = durationMs > 0 ? static_cast<uint32_t>(durationMs) : 0;
    g_mine.start(c, now);
    return nullptr;
}

// Each frame.
void step(Ped me, uint64_t now) {
    if (now < g_nextAt) return;
    g_nextAt = now + emote::kLookMs;
    if (g_mine.now.any()) g_mine.look(gearsync::playingAnim(me, g_mine.now.dict, g_mine.now.clip) == 1, able(me), now);
    if (g_myId < 0 || g_mine.now == g_said) return;
    g_said = g_mine.now;
    pushNode(static_cast<uint16_t>(g_myId), emote::NODE_EMOTE, emote::write(g_said));
    if (++g_lines <= 60)
        logf(g_said.any() ? "emote: we play 0x%08X/0x%08X (%u ms, 0: until stopped); sent" : "emote: ours is over; sent", g_said.dict,
             g_said.clip, g_said.ms);
}

// An EMOTE node from a player. false: not one.
bool onNode(uint16_t from, uint8_t node, const std::vector<uint8_t>& d) {
    if (node != emote::NODE_EMOTE) return false;
    emote::Clip c;
    if (emote::read(d, c)) g_theirs[from].heard(c);
    return true;
}

// The copy of player `id`, for stanceRemote: `ours` its stance is this one. Do::Play has been done on return.
emote::Do copy(uint16_t id, Remote& rm, bool ours, bool mayStart, bool mayGoOn, uint64_t now) {
    auto it = g_theirs.find(id);
    if (it == g_theirs.end()) return ours ? emote::Do::Stop : emote::Do::None;
    emote::Theirs& t = it->second;
    if (!t.due(now) && !(ours && !mayGoOn) && ours == t.on) return emote::Do::None;
    if (!ours) t.on = false;  // something else took the copy over
    emote::In in;
    in.ped = pedId(rm.ped);
    in.server = sharedNow(now);
    in.mayStart = mayStart;
    in.mayGoOn = mayGoOn;
    in.exists = t.on || dictExists(t.want.dict);
    in.loaded = in.exists && gearsync::dictLoaded(t.want.dict);
    in.plays = t.on && gearsync::playingAnim(rm.ped, t.played.dict, t.played.clip) == 1;
    const emote::Do what = t.step(in, now);
    const bool say = what != emote::Do::None && what != emote::Do::Ask && ++g_lines <= 60;
    if (what == emote::Do::Ask) {
        gearsync::requestDict(t.want.dict);
    } else if (what == emote::Do::Play) {
        if (!playOn(rm.ped, t.want.dict, t.want.clip, t.left)) logf("emote: PLAY_ENTITY_SCRIPTED_ANIM faulted (guarded)");
        if (say) logf("emote: player %u's copy plays 0x%08X/0x%08X, %d ms (-1: until stopped)", id, t.want.dict, t.want.clip, t.left);
    } else if (what == emote::Do::Stop) {
        gearsync::stopAnim(rm.ped, t.played.dict, t.played.clip);
        if (say) logf("emote: player %u's copy stops", id);
    } else if (say) {
        logf("emote: player %u's 0x%08X/0x%08X %s", id, t.want.dict, t.want.clip,
             what == emote::Do::Over ? "is over on its copy" : in.exists ? "did not load in 8 s: not played" : "is not in this game: not played");
    }
    return what;
}

void forget(uint16_t id) { g_theirs.erase(id); }

// After WELCOME: ours is said again.
void hello() {
    g_theirs.clear();
    g_said = emote::Clip{};
}

}  // namespace emotesync
