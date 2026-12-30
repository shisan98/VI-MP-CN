// An animation a resource plays on its player (L9): emote.h has the node and the rules. Ours: scriptPedAnim (TaskPlayAnim)
// starts it; ten times a second, whether our ped still plays it (it ended, ClearPedTasks, StopAnimTask, a fall). Theirs:
// one for the upper body only goes on over the copy's walk (upper); any other is a stance of the copy (animsync.h
// stanceRemote, stance 10), with no walk order while it plays. Included by vimp.cpp. Log: "emote:" lines.
// The natives, as this build's exe has them (each read in it): PLAY_ENTITY_SCRIPTED_ANIM copies its parameters into a task
// of its own; DOES_ANIM_DICT_EXIST looks a hash up in the game's list, so any value may be asked.
#pragma once

namespace emotesync {

constexpr uint64_t kDictExists = 0xF280EAF2AC80BB34ull;

emote::Mine g_mine;
emote::Clip g_said;
uint64_t g_nextAt = 0;
std::map<uint16_t, emote::Theirs> g_theirs;
int g_lines = 0, g_ownLines = 0;  // lines said: about the copies, about ours

bool dictExists(uint32_t dict) {
    __try { return gta::invoke<BOOL>(kDictExists, dict) != 0; } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool playOn(Ped p, const scriptpeds::Anim& a) {
    alignas(16) static uint8_t block[scriptpeds::kAnimBlock];
    scriptpeds::animParams(block, a);
    return gearsync::playScripted(p, block);
}
// Where in the clip the ped is, 0 to 1; -1: the game failed.
float phaseOf(Ped p, uint32_t dict, uint32_t clip) {
    __try { return ENTITY::GET_ENTITY_ANIM_CURRENT_TIME(p, static_cast<int>(dict), static_cast<int>(clip)); } __except (EXCEPTION_EXECUTE_HANDLER) { return -1.0f; }
}
bool able(Ped me) {
    return me.valid() && !ENTITY::IS_ENTITY_DEAD(me) && !PED::IS_PED_IN_ANY_VEHICLE(me, FALSE, FALSE, FALSE) && !pedread::read(me, pedread::State::ragdoll);
}

// TaskPlayAnim on our own ped; null: asked, else why not.
const char* play(Ped me, const scriptpeds::Anim& a) {
    if (!able(me)) return "you are dead, down or in a vehicle";
    if (!gearsync::dictLoaded(a.dict)) return "the dictionary is not loaded";
    if (!playOn(me, a)) return "the game failed";
    const uint64_t now = nowMs();
    emote::Clip c;
    auto hundredths = [](float s) { return static_cast<uint8_t>(std::clamp(s * 100.0f + 0.5f, 0.0f, 255.0f)); };
    c.dict = a.dict, c.clip = a.clip, c.at = sharedNow(now), c.ms = a.ms > 0 ? static_cast<uint32_t>(a.ms) : 0;
    c.flags = static_cast<uint8_t>(a.flags & (emote::kLoop | emote::kHold | emote::kUpper)), c.in = hundredths(a.in), c.out = hundredths(a.out);
    g_mine.start(c, now);
    return nullptr;
}

// Each frame.
void step(Ped me, uint64_t now) {
    if (now < g_nextAt) return;
    g_nextAt = now + emote::kLookMs;
    if (g_mine.now.any()) {
        const bool plays = gearsync::playingAnim(me, g_mine.now.dict, g_mine.now.clip) == 1;
        if (plays) g_mine.phase(phaseOf(me, g_mine.now.dict, g_mine.now.clip), now);
        g_mine.look(plays, able(me), now);
    }
    if (g_myId < 0 || g_mine.now == g_said) return;
    const bool length = g_mine.now.same(g_said);  // only how long the clip is
    g_said = g_mine.now;
    pushNode(static_cast<uint16_t>(g_myId), emote::NODE_EMOTE, emote::write(g_said));
    if (!length && ++g_ownLines <= 60)
        logf(g_said.any() ? "emote: we play 0x%08X/0x%08X (%u ms, 0: until stopped); sent" : "emote: ours is over; sent", g_said.dict,
             g_said.clip, g_said.ms);
}

// Hands up (TASK_HANDS_UP): in this build the task runs and the arms stay down, on a player's ped and on a copy (2026-12-26,
// seven ways of asking). The game's own clip of an arrest, over the upper body, raises them, and the task goes on under it.
const Hash kArmsDict = joaatName("gameplay@locomotion@male_type@arrest@handsup@unarmed@normal"), kArmsClip = joaatName("loop");
void arms(Ped p, ArmsUp& a, bool up, uint64_t now) {
    if (!up) {
        if (a.on && p.valid()) gearsync::stopAnim(p, kArmsDict, kArmsClip);
        a = ArmsUp{};
        return;
    }
    if (now < a.next) return;
    a.next = now + 250;
    if (!gearsync::dictLoaded(kArmsDict)) {
        gearsync::requestDict(kArmsDict);
        return;
    }
    if (gearsync::playingAnim(p, kArmsDict, kArmsClip) == 1) return;
    if (a.tries >= 20) return;  // a ped that cannot play it
    ++a.tries;
    scriptpeds::Anim c;
    c.dict = kArmsDict, c.clip = kArmsClip, c.flags = 49;  // repeats, the upper body, beside its task
    a.on = playOn(p, c) || a.on;
    if (a.tries == 1) logf("activity: hands up: the arms go up with the game's arrest clip");
}
// Our own, each frame.
void ownArms(Ped me, bool up, uint64_t now) {
    static ArmsUp mine;
    arms(me, mine, up && able(me) && !g_mine.now.any(), now);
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
    if (ours && !t.on && t.want.upper()) return emote::Do::Stop;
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
        scriptpeds::Anim a;
        a.dict = t.want.dict, a.clip = t.want.clip, a.ms = t.left, a.flags = t.want.flags, a.start = t.from;
        a.in = t.want.in / 100.0f, a.out = t.want.out / 100.0f;
        if (!playOn(rm.ped, a)) logf("emote: PLAY_ENTITY_SCRIPTED_ANIM faulted (guarded)");
        if (say) logf("emote: player %u's copy plays 0x%08X/0x%08X, %d ms (-1: until stopped) from %.2f, flags %u", id, t.want.dict, t.want.clip, t.left, t.from, t.want.flags);
    } else if (what == emote::Do::Stop) {
        gearsync::stopAnim(rm.ped, t.played.dict, t.played.clip);
        if (say) logf("emote: player %u's copy stops", id);
    } else if (say) {
        logf("emote: player %u's 0x%08X/0x%08X %s", id, t.want.dict, t.want.clip,
             what == emote::Do::Over ? "is over on its copy" : in.exists ? "did not load in 8 s: not played" : "is not in this game: not played");
    }
    return what;
}

// Whether what the copy of `id` plays, or is to play, is for the upper body only: then it has no stance of its own (it
// walks on, stanceRemote leaves it to upper()).
bool isUpper(uint16_t id) {
    auto it = g_theirs.find(id);
    return it != g_theirs.end() && (it->second.on ? it->second.played : it->second.want).upper();
}
// Each frame, for a copy on foot: `may`, nothing else has its body.
void upper(uint16_t id, Remote& rm, bool may, uint64_t now) {
    if (isUpper(id)) copy(id, rm, g_theirs[id].on, may, may, now);
}

void forget(uint16_t id) { g_theirs.erase(id); }

// After WELCOME: ours is said again.
void hello() {
    g_theirs.clear();
    g_said = emote::Clip{};
}

}  // namespace emotesync
