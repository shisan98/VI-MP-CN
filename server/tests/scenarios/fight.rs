//! Fist fights through the server over every network a player may have: each blow and its damage, the end of the fight,
//! and what is left of it when somebody dies, leaves, comes back, comes late or changes their mind about PvP.
//!
//! The numbers of every network, told to delivered:
//! `cargo test --release -p vimp-server --test sim fight_table -- --ignored --nocapture`

use std::collections::{BTreeMap, BTreeSet};

use super::{addr, Conditions, Config, World};
use vimp_proto::client::Client;
use vimp_proto::sim::Rng;
use vimp_proto::{blob, health, melee, read_health, read_life, read_melee, Pose, EVENT_MELEE, NODE_HEALTH};
use vimp_server::pvp::Rule;
use vimp_server::ScriptIn;

/// The weapon of the fight and of its hits: the server passes it on as it is.
const FISTS: u64 = 0xF157;
/// Health no fight here gets through.
const TOUGH: i16 = 30_000;
/// The real client drops a blow it hears of this long after it was thrown (client/vimp.cpp, the copies' events).
const TOO_LATE_MS: u32 = 2_000;
/// The real client says a fight that goes on again this often (client/anim.h, kMeleeSayAgainMs).
const SAY_AGAIN_MS: u64 = 4_000;
/// No blow is longer on its way than this over any network here, a two second blackout included.
const LONGEST_MS: u64 = 6_000;

/// Which game a fighter plays: what its EVENT_MELEE says, and which network it speaks.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Game {
    /// The next one: as `Clips`, and it counts its lives (the end of HEALTH, HIT and HURT).
    Lives,
    /// After 0.3.8-beta.1: the move and its clips, in every one (31 bytes).
    Clips,
    /// 0.3.5 to 0.3.8-beta.1: the move, when one starts (27 bytes; 23 without).
    Moves,
    /// Before 0.3.1: only that they fight (23 bytes), and none of the newer network.
    Plain,
}

impl Game {
    /// Its EVENT_MELEE; `mv` 0: no move starts.
    fn melee(self, phase: u8, to: u16, mv: u32) -> Vec<u8> {
        let mut d = melee(phase, to, FISTS, [1.0, 2.0, 3.0], if self == Game::Moves { mv } else { 0 });
        if matches!(self, Game::Clips | Game::Lives) {
            d.extend(mv.to_le_bytes());
            d.extend(mv.wrapping_mul(0x0101).to_le_bytes());
        }
        d
    }
}

/// What happens next in a fight.
#[derive(Clone, Copy, Debug)]
enum Act {
    /// A move starts.
    Blow { who: usize, to: usize, mv: u32 },
    /// One lands: the attacker's game says so.
    Lands { who: usize, to: usize },
    /// The fight ends.
    Stops { who: usize, to: usize },
    /// A line goes dead (everyone's without `who`), and comes back.
    Cut { who: Option<usize>, dead: bool },
}

/// A MELEE as told or as it came: when, the time it carries, what it says.
type Told = (u64, u32, Vec<u8>);

/// A hit, as told (`other`: at whom) or as it hurt (`other`: whose).
#[derive(Clone, Copy, Debug, PartialEq)]
struct Hit {
    when: u64,
    other: u16,
    damage: u16,
    /// The life of the victim it was thrown at, or hurt.
    life: u32,
}

/// All that one network id told in its stay.
struct Voice {
    by: usize,
    melee: Vec<Told>,
    hits: Vec<Hit>,
    gone: bool,
}

/// A fighter's own game.
struct Fighter {
    game: Game,
    /// Who plays it: name and key.
    name: usize,
    at: Pose,
    hp: i16,
    /// Which life it is in, and when the next one begins while it lies dead.
    life: u32,
    alive_at: Option<u64>,
    died: BTreeMap<u32, u64>,
    /// The health said last, and when.
    said: (u64, Option<(i16, bool)>),
    greeted: bool,
    fighting: bool,
    /// What came: the others' MELEE, and the HURTs it took (a dead player's game takes none).
    seen: BTreeMap<u16, Vec<Told>>,
    hurts: Vec<Hit>,
    /// Since when it knows each of the others.
    met: BTreeMap<u16, u64>,
    read: (usize, usize),
}

/// Fighters around each other, all in sight of all.
struct Ring {
    w: World,
    f: Vec<Fighter>,
    voices: BTreeMap<u16, Voice>,
    max_hp: i16,
    /// How long a dead player lies there.
    respawn_ms: u64,
    /// Hits go through the scripts, as on a real server (main.rs).
    scripted: bool,
    /// What must never be, seen on the way.
    broken: Vec<String>,
    /// Bytes the server sent.
    down: usize,
}

impl Ring {
    fn new(games: &[Game], cond: Conditions, seed: u64) -> Ring {
        Ring::with(Config::default(), games, cond, seed)
    }

    fn with(cfg: Config, games: &[Game], cond: Conditions, seed: u64) -> Ring {
        let w = World::with(Config { max: 64, ..cfg }, cond, seed);
        let scripted = seed % 2 == 0;
        let mut r = Ring { w, f: Vec::new(), voices: BTreeMap::new(), max_hp: TOUGH, respawn_ms: 5_000, scripted, broken: Vec::new(), down: 0 };
        r.w.core.script_damage = scripted;
        for game in games {
            r.join(*game);
        }
        r.all_in().expect("a ring of fighters");
        r
    }

    /// One more, from an address of its own; not in yet.
    fn join(&mut self, game: Game) -> usize {
        let i = self.w.begin_join("");
        self.f.push(self.fighter(i, game));
        self.start(i, i);
        i
    }

    fn fighter(&self, i: usize, game: Game) -> Fighter {
        Fighter {
            game,
            name: i,
            // Two metres apart, in rows of six.
            at: Pose { pos: [(i % 6) as f32 * 2.0, (i / 6) as f32 * 2.0, 0.0], ..Pose::default() },
            hp: self.max_hp,
            life: 0,
            alive_at: None,
            died: BTreeMap::new(),
            said: (0, None),
            greeted: false,
            fighting: false,
            seen: BTreeMap::new(),
            hurts: Vec::new(),
            met: BTreeMap::new(),
            read: (0, 0),
        }
    }

    /// The game at `i`, played by player `name`, starts to join.
    fn start(&mut self, i: usize, name: usize) {
        self.f[i].name = name;
        let mut c = Client::new(&format!("P{name}"));
        c.key = Some(format!("{name:032}")); // as long as an install's: who comes back with it takes the old one's place
        if self.f[i].game != Game::Plain {
            c.set_rto(true, true);
        }
        self.w.cl[i] = c;
    }

    fn forget(&mut self, i: usize) {
        if let Some(v) = self.w.cl[i].id.and_then(|id| self.voices.get_mut(&id)) {
            v.gone = true;
        }
        let life = self.f[i].life + u32::from(self.max_hp != TOUGH);
        self.f[i] = Fighter { life, ..self.fighter(i, self.f[i].game) };
    }

    /// `i`'s game joins again on the same socket, as the real one does when the server was silent for 8 s. What was on its
    /// way to and from its old session still comes.
    fn rejoin(&mut self, i: usize) {
        let name = self.f[i].name;
        self.forget(i);
        self.f[i].name = name;
        self.w.cl[i].rejoin();
    }

    /// `i`'s game ends, with a goodbye or without one.
    fn quit(&mut self, i: usize, bye: bool) {
        if bye {
            let b = self.w.cl[i].bye();
            self.w.net.send(self.w.now, i + 1, super::SERVER, b);
        }
        self.forget(i);
        self.w.dead[i] = true;
    }

    /// Everyone still here.
    fn here(&self) -> Vec<usize> {
        (0..self.f.len()).filter(|&i| !self.w.dead[i]).collect()
    }

    fn id(&self, i: usize) -> u16 {
        self.w.id(i)
    }

    /// Until everyone here is in, sees everyone with their health, and has nothing left to send.
    fn all_in(&mut self) -> Result<(), String> {
        let end = self.w.now + 60_000;
        loop {
            let on = self.here();
            let missing = on.iter().find_map(|&i| {
                if self.w.cl[i].id.is_none() {
                    return Some(format!("P{i} is not in"));
                }
                if self.w.now >= end && self.w.cl[i].unacked() > 0 {
                    return Some(format!("P{i} has {} items no one takes", self.w.cl[i].unacked()));
                }
                let unseen = on.iter().find(|&&j| i != j && self.health(i, j).is_none());
                unseen.map(|j| format!("P{i} does not see P{j}")).or((self.w.cl[i].unacked() > 0).then(String::new))
            });
            match missing {
                None => {
                    self.run(200);
                    return Ok(());
                }
                Some(what) if self.w.now >= end => return Err(format!("after a minute {what}")),
                Some(_) => self.frame(),
            }
        }
    }

    /// The health of `j` as `i` knows it.
    fn health(&self, i: usize, j: usize) -> Option<(i16, bool)> {
        self.health_of(i, self.w.cl[j].id?)
    }

    fn health_of(&self, i: usize, id: u16) -> Option<(i16, bool)> {
        read_health(self.health_node(i, id)?)
    }

    fn health_node(&self, i: usize, id: u16) -> Option<&[u8]> {
        Some(&self.w.cl[i].remotes.get(&id)?.nodes.get(&NODE_HEALTH)?.1)
    }

    /// The health a game says: what is left of it and, where fighters die, of which life it is.
    fn worded(&self, f: &Fighter) -> (i16, bool) {
        let life = if self.max_hp == TOUGH { 0 } else { f.life as i16 * 1_000 };
        (life + f.hp, f.alive_at.is_some())
    }

    fn life_of(&self, hp: i16) -> u32 {
        if self.max_hp == TOUGH { 0 } else { (hp / 1_000) as u32 }
    }

    /// Fighter `to` as `who`'s game knows them: the newest copy of theirs there, 0 when there is none.
    fn copy(&self, who: usize, to: usize) -> u16 {
        let c = &self.w.cl[who];
        c.remotes.keys().copied().filter(|id| self.voices.get(id).is_some_and(|v| v.by == to)).max().unwrap_or(0)
    }

    fn act(&mut self, a: Act) {
        match a {
            Act::Blow { who, to, mv } => self.tell(who, 1, self.copy(who, to), mv),
            Act::Stops { who, to } => self.tell(who, 0, self.copy(who, to), 0),
            Act::Lands { who, to } => self.land(who, self.copy(who, to)),
            Act::Cut { who, dead } => {
                let nodes: Vec<usize> = who.map_or_else(|| (1..=self.f.len()).collect(), |i| vec![i + 1]);
                for n in nodes {
                    if dead {
                        self.w.net.own.insert(n, Conditions { loss: 1.0, ..self.w.net.cond });
                    } else {
                        self.w.net.own.remove(&n);
                    }
                }
            }
        }
    }

    fn tell(&mut self, who: usize, phase: u8, to: u16, mv: u32) {
        let f = &mut self.f[who];
        let up = f.greeted && !self.w.dead[who] && f.alive_at.is_none();
        let (true, Some(id)) = (up && (phase == 1 || f.fighting), self.w.cl[who].id) else { return };
        f.fighting = phase == 1;
        let (now, local, data) = (self.w.now, self.w.now + self.w.skew[who], f.game.melee(phase, to, mv));
        let t = self.w.cl[who].server_now(local).expect("in");
        self.w.cl[who].event(id, EVENT_MELEE, data.clone(), local);
        self.voices.get_mut(&id).expect("greeted").melee.push((now, t, data));
    }

    /// A blow of `who` lands on the copy of player `to`, unless one of the two lies dead there.
    fn land(&mut self, who: usize, to: u16) {
        let Some((hp, false)) = self.health_of(who, to) else { return };
        let up = self.f[who].greeted && !self.w.dead[who] && self.f[who].alive_at.is_none();
        let (true, Some(id)) = (up, self.w.cl[who].id) else { return };
        let life = self.life_of(hp);
        let (when, v) = (self.w.now, self.voices.get_mut(&id).expect("greeted"));
        let damage = 30 + (v.hits.len() % 100) as u16;
        v.hits.push(Hit { when, other: to, damage, life });
        let mut hit = blob::hit(to, damage, FISTS);
        if self.f[who].game == Game::Lives {
            hit.extend(self.health_node(who, to).and_then(read_life));
        }
        self.w.cl[who].send_blob(blob::KIND_HIT, &hit);
    }

    /// 10 ms: the games, the network, and what came of it.
    fn frame(&mut self) {
        let now = self.w.now;
        for i in self.here() {
            if let Some(id) = self.w.cl[i].id {
                self.live(i, id, now);
            }
        }
        let down = &mut self.down;
        self.w.frame_observed(|_, b| *down += b.len());
        if self.scripted {
            for s in self.w.core.take_script_in() {
                if let ScriptIn::WeaponDamage { from, target, damage, weapon, life } = s {
                    self.w.core.deliver_hurt(from, target, damage, weapon, life);
                }
            }
        }
        for i in self.here() {
            self.hear(i, now);
        }
    }

    fn live(&mut self, i: usize, id: u16, now: u64) {
        if !self.f[i].greeted {
            self.f[i].greeted = true;
            self.voices.insert(id, Voice { by: i, melee: Vec::new(), hits: Vec::new(), gone: false });
            if self.f[i].game != Game::Plain {
                let flags = blob::NET_BATCH | blob::NET_QUANT | blob::NET_PACKED | blob::NET_TOKEN | blob::NET_PLAYER_BASELINE;
                self.w.cl[i].hello_net(flags);
            }
            self.w.cl[i].send_blob(blob::KIND_HELLO_COMBAT, &[]);
        }
        let pose = self.f[i].at;
        self.w.walk(i, pose);
        if self.f[i].alive_at.is_some_and(|at| now >= at) {
            self.f[i].alive_at = None;
            self.f[i].life += 1;
            self.f[i].hp = self.max_hp;
        }
        // Its health, four times a second at most; a death or a new life at once.
        let word = self.worded(&self.f[i]);
        let (when, said) = self.f[i].said;
        if said != Some(word) && (said.is_none_or(|s| s.1 != word.1) || now >= when + 250) {
            self.f[i].said = (now, Some(word));
            let mut node = health(word.0, word.1);
            node.extend((self.f[i].game == Game::Lives).then_some(self.f[i].life as u8));
            self.w.cl[i].set_node(id, NODE_HEALTH, node);
        }
        // A fight that goes on without a blow is said again.
        let last = self.voices[&id].melee.last().map(|m| (m.0, read_melee(&m.2).expect("ours").1));
        if let (true, Some((when, to))) = (self.f[i].fighting, last) {
            if now >= when + SAY_AGAIN_MS {
                self.tell(i, 1, to, 0);
            }
        }
    }

    fn hear(&mut self, i: usize, now: u64) {
        let c = &self.w.cl[i];
        let (events, blobs) = std::mem::replace(&mut self.f[i].read, (c.events.len(), c.blobs.len()));
        for id in c.remotes.keys() {
            self.f[i].met.entry(*id).or_insert(now);
        }
        for (net, t, kind, data) in &c.events[events..] {
            if *kind == EVENT_MELEE {
                self.f[i].seen.entry(*net).or_default().push((now, *t, data.clone()));
            }
        }
        let hurts = c.blobs[blobs..].iter().filter(|b| b.0 == blob::KIND_HURT);
        let hurts: Vec<_> = hurts.filter_map(|b| Some((blob::read_hurt(&b.1)?, blob::hit_life(&b.1)))).collect();
        for ((from, damage, weapon), life) in hurts {
            if weapon != FISTS || !self.voices.contains_key(&from) {
                self.broken.push(format!("P{i} was hurt by {from} with {weapon:X}"));
            }
            let f = &mut self.f[i];
            if f.alive_at.is_some() {
                continue; // "not taken: we are dead" (client/combatsync.h)
            }
            if f.game == Game::Lives && life.is_some_and(|l| l != f.life as u8) {
                continue;
            }
            f.hurts.push(Hit { when: now, other: from, damage, life: f.life });
            f.hp = (f.hp - damage as i16).max(0);
            if f.hp == 0 {
                f.died.insert(f.life, now);
                // The dead fight no one, and their game says so.
                let to = self.w.cl[i].id.and_then(|id| self.voices[&id].melee.last()).and_then(|m| read_melee(&m.2)).map_or(0, |m| m.1);
                self.tell(i, 0, to, 0);
                self.f[i].alive_at = Some(now + self.respawn_ms);
            }
        }
    }

    fn run(&mut self, ms: u64) {
        let end = self.w.now + ms;
        while self.w.now < end {
            self.frame();
        }
    }

    /// The plan, from now on.
    fn play(&mut self, plan: &[(u64, Act)]) {
        let start = self.w.now;
        let mut left = plan.iter().peekable();
        while left.peek().is_some() {
            while let Some((_, a)) = left.next_if(|p| self.w.now >= start + p.0) {
                self.act(*a);
            }
            self.frame();
        }
    }

    /// Until everything told has come, and then a little more, for what should not come.
    fn settle(&mut self) {
        let end = self.w.now + 20_000;
        while self.w.now < end && (self.f.iter().any(|f| f.alive_at.is_some()) || self.verdict().is_err()) {
            self.run(50);
        }
        self.run(500);
    }

    /// Whether every blow told came to everyone here, once, in order and with the end of the fight last; every hit to its
    /// victim, once, in order and in the life it was thrown at; and whether all agree on everyone's health.
    fn verdict(&self) -> Result<(), String> {
        if let Some(b) = self.broken.first() {
            return Err(b.clone());
        }
        for to in self.here() {
            let f = &self.f[to];
            let Some(me) = self.w.cl[to].id else { return Err(format!("P{to} is not in")) };
            let nothing = Vec::new();
            for (id, v) in self.voices.iter().filter(|(id, _)| **id != me) {
                let seen = f.seen.get(id).unwrap_or(&nothing);
                follows(&v.melee, seen, f.met.get(id).copied(), v.gone).map_err(|e| format!("the MELEE of P{} (id {id}) at P{to}: {e}", v.by))?;
                let mut thrown = v.hits.iter().filter(|h| h.other == me);
                for t in f.hurts.iter().filter(|h| h.other == *id) {
                    // What it passes over did not come: it found its victim dead, or its sender left before it was there.
                    let found = thrown.by_ref().take_while(|h| h.when <= t.when).find(|h| {
                        let excused = f.died.get(&h.life).is_some_and(|at| *at < h.when + LONGEST_MS) || v.gone;
                        (h.damage, h.life) == (t.damage, t.life) || !excused
                    });
                    match found {
                        Some(h) if (h.damage, h.life) == (t.damage, t.life) => {}
                        Some(h) => return Err(format!("a hit of P{} on P{to} did not come: {h:?}, then {t:?}", v.by)),
                        None => return Err(format!("P{to} took a hit of P{} not thrown at that life, or took it twice: {t:?}", v.by)),
                    }
                }
                if let Some(h) = thrown.find(|h| !f.died.get(&h.life).is_some_and(|at| *at < h.when + LONGEST_MS) && !v.gone) {
                    return Err(format!("a hit of P{} on P{to} did not come: {h:?}", v.by));
                }
            }
            for other in self.here().into_iter().filter(|&i| i != to) {
                let real = self.worded(&self.f[other]);
                if self.health(to, other) != Some(real) {
                    return Err(format!("P{other} has {real:?}, P{to} believes {:?}", self.health(to, other)));
                }
            }
        }
        Ok(())
    }

    /// Told to delivered, of every blow and end of these fighters, to every player who saw it.
    fn delays_of(&self, who: &[usize]) -> Vec<u32> {
        let mut out = Vec::new();
        for f in &self.f {
            for (id, seen) in f.seen.iter().filter(|(id, _)| who.contains(&self.voices[id].by)) {
                let told: BTreeMap<u32, u64> = self.voices[id].melee.iter().map(|m| (m.1, m.0)).collect();
                out.extend(seen.iter().filter_map(|m| Some((m.0 - told.get(&m.1)?) as u32)));
            }
        }
        out.sort_unstable();
        out
    }

    /// Hits, told to taken.
    fn hurt_delays(&self) -> Vec<u32> {
        let mut out = Vec::new();
        for f in &self.f {
            let mut from: BTreeMap<u16, usize> = BTreeMap::new();
            for h in &f.hurts {
                let at = from.entry(h.other).or_default();
                let hits = &self.voices[&h.other].hits;
                if let Some(k) = (*at..hits.len()).find(|&k| (hits[k].damage, hits[k].life) == (h.damage, h.life)) {
                    out.push((h.when - hits[k].when) as u32);
                    *at = k + 1;
                }
            }
        }
        out.sort_unstable();
        out
    }
}

/// Whether what a player saw of a fight (`seen`) is what was told of it: all of it, once and in order, from the moment the
/// two met. Who comes in the middle of one is first told by the server that it goes on: the last thing told before, without
/// its move. Of a player who left (`gone`), what was still on its way may be missing at the end.
fn follows(told: &[Told], seen: &[Told], met: Option<u64>, gone: bool) -> Result<(), String> {
    let met = met.unwrap_or(u64::MAX);
    let same = |a: &Told, b: &Told| (a.1, &a.2) == (b.1, &b.2);
    let find = |s: &Told| told.iter().position(|t| same(t, s));
    let (goes_on, seen) = match seen.split_first() {
        Some((s, rest)) if find(s).is_none() => (Some(s), rest),
        _ => (None, seen),
    };
    let start = seen.first().map_or(told.len(), |s| find(s).unwrap_or(told.len()));
    if let Some(s) = goes_on {
        let still = |t: &Told| {
            let mut d = t.2.clone();
            d.iter_mut().skip(23).for_each(|b| *b = 0);
            t.0 <= s.0 && d[0] == 1 && d == s.2
        };
        if !told[if gone { 0 } else { start.saturating_sub(1) }..start].iter().any(still) {
            return Err(format!("a fight that does not go on: {:?}", read_melee(&s.2)));
        }
    }
    let run = told[start..].iter().zip(seen).take_while(|(a, b)| same(a, b)).count();
    if run < seen.len() {
        return Err(format!("told {}, seen {}: the {}th seen was not told next", told.len(), seen.len(), run + 1));
    }
    if start + run < told.len() && !gone {
        return Err(format!("told {}, seen {}: the last {} are missing", told.len(), seen.len(), told.len() - start - run));
    }
    if let Some(t) = told[..start].iter().find(|t| t.0 >= met && !gone) {
        return Err(format!("told {}, seen {}: they knew each other from {met} on, the one told at {} is missing", told.len(), seen.len(), t.0));
    }
    Ok(())
}

/// Everyone in pairs (an odd one takes on the first), both hitting: `fights` fights each of `combos` combos of four blows, a
/// blow 250 to 450 ms after the last (a player's fastest is about 450), now and then the same move again, three out of four
/// landing 100 to 300 ms after they start.
fn brawl(n: usize, seed: u64, fights: usize, combos: usize) -> Vec<(u64, Act)> {
    let mut rng = Rng::new(seed ^ 0xB01D);
    let mut plan = Vec::new();
    for who in 0..n {
        let to = if who ^ 1 < n { who ^ 1 } else { 0 };
        let mut t = rng.next_u64() % 400;
        let mut mv = 1;
        for _ in 0..fights {
            for _ in 0..combos {
                for _ in 0..4 {
                    mv = if rng.chance(0.3) { mv } else { 1 + (rng.next_u64() % 80) as u32 };
                    plan.push((t, Act::Blow { who, to, mv }));
                    if rng.chance(0.75) {
                        plan.push((t + 100 + rng.next_u64() % 201, Act::Lands { who, to }));
                    }
                    t += 250 + rng.next_u64() % 201;
                }
                t += 200 + rng.next_u64() % 500;
            }
            plan.push((t, Act::Stops { who, to }));
            t += 300 + rng.next_u64() % 500;
        }
    }
    plan.sort_by_key(|p| p.0);
    plan
}

fn net(delay_ms: u64, jitter_ms: u64, loss: f64) -> Conditions {
    Conditions { loss, duplicate: if delay_ms + jitter_ms > 0 || loss > 0.0 { 0.05 } else { 0.0 }, delay_ms, jitter_ms }
}

/// Every network of the suite: 0 to 300 ms one way, jitter up to as much again, 0 to 15 % loss, one datagram in twenty twice.
fn networks() -> Vec<Conditions> {
    let mut out = Vec::new();
    for delay in [0, 100, 200, 300] {
        for jitter in [0, delay / 2, delay].into_iter().collect::<BTreeSet<_>>() {
            for loss in [0.0, 0.05, 0.15] {
                out.push(net(delay, jitter, loss));
            }
        }
    }
    out
}

fn name(c: &Conditions) -> String {
    format!("{} ms +{} jitter, {} % loss", c.delay_ms, c.jitter_ms, (c.loss * 100.0).round())
}

/// Half with today's game, the rest with older ones.
fn mixed(n: usize) -> Vec<Game> {
    (0..n).map(|i| [Game::Clips, Game::Clips, Game::Moves, Game::Plain][(i + i / 4) % 4]).collect()
}

/// `f` of every item, on as many threads as there are processors; one that fails fails the test.
fn each<T: Sync, R: Send>(items: &[T], f: impl Fn(usize, &T) -> R + Sync) -> Vec<R> {
    let next = std::sync::atomic::AtomicUsize::new(0);
    let threads = std::thread::available_parallelism().map_or(4, |n| n.get()).min(items.len().max(1));
    let run = || {
        let mut mine = Vec::new();
        loop {
            let i = next.fetch_add(1, std::sync::atomic::Ordering::Relaxed);
            let Some(it) = items.get(i) else { return mine };
            mine.push((i, f(i, it)));
        }
    };
    let mut out: Vec<(usize, R)> = std::thread::scope(|s| {
        let hands: Vec<_> = (0..threads).map(|_| s.spawn(run)).collect();
        hands.into_iter().flat_map(|h| h.join().unwrap_or_else(|e| std::panic::resume_unwind(e))).collect()
    });
    out.sort_by_key(|o| o.0);
    out.into_iter().map(|o| o.1).collect()
}

/// Runs every case and fails with all that went wrong, not only the first.
fn all_good<T: Sync>(cases: &[T], f: impl Fn(usize, &T) -> Result<(), String> + Sync) {
    let bad: Vec<String> = each(cases, f).into_iter().filter_map(|r| r.err()).collect();
    assert!(bad.is_empty(), "{} of {} went wrong:\n{}", bad.len(), cases.len(), bad.join("\n"));
}

/// A brawl of `n` over `cond`, to its end.
fn fought(n: usize, cond: Conditions, seed: u64, fights: usize, combos: usize) -> Ring {
    let mut r = Ring::new(&mixed(n), cond, seed);
    r.play(&brawl(n, seed, fights, combos));
    r.settle();
    r
}

/// Two, three and eight fighters over every network: each blow of each of them comes to all the others once and in order,
/// the end of a fight after its last blow, each hit to its victim once, and everyone ends up with the same health for
/// everyone.
#[test]
fn every_blow_comes_once_and_in_order_over_every_network() {
    let mut cases = Vec::new();
    for n in [2, 3, 8] {
        cases.extend(networks().into_iter().map(|c| (n, c)));
    }
    assert_eq!(cases.len(), 3 * 30);
    all_good(&cases, |k, &(n, cond)| fought(n, cond, 1 + k as u64, 2, 2).verdict().map_err(|e| format!("{n} fighters, {}: {e}", name(&cond))));
}

/// The same with 32, a full server.
#[test]
fn thirty_two_fighters_lose_no_blow() {
    all_good(&networks(), |k, cond| fought(32, *cond, 101 + k as u64, 1, 1).verdict().map_err(|e| format!("{}: {e}", name(cond))));
}

/// The judge of these tests: it sees a blow lost, told twice or out of order, an end before its blow, a hit lost, taken twice
/// or by the wrong life, and a health someone has wrong.
#[test]
fn the_judge_sees_what_is_wrong() {
    let good = || fought(3, net(100, 50, 0.05), 7, 1, 1);
    assert_eq!(good().verdict(), Ok(()));
    let spoilt: [(&str, fn(&mut Ring)); 10] = [
        ("a blow lost", |r| drop(r.seen(0, 1).remove(2))),
        ("the end lost", |r| drop(r.seen(0, 1).pop())),
        ("a blow told twice", |r| {
            let m = r.seen(0, 1)[2].clone();
            r.seen(0, 1).insert(2, m);
        }),
        ("two blows the other way round", |r| r.seen(0, 1).swap(1, 2)),
        ("a fight that does not go on", |r| {
            let m = r.seen(0, 1)[1].clone();
            r.seen(0, 1).insert(0, (m.0, m.1 + 1, m.2));
        }),
        ("the end before the last blow", |r| {
            let n = r.seen(0, 1).len();
            r.seen(0, 1).swap(n - 1, n - 2);
        }),
        ("a hit lost", |r| {
            r.f[0].hurts.remove(1);
        }),
        ("a hit taken twice", |r| {
            let h = r.f[0].hurts[1];
            r.f[0].hurts.insert(1, h);
        }),
        ("a hit in another life", |r| r.f[0].hurts[1].life += 1),
        ("a health of their own", |r| r.f[0].hp -= 1),
    ];
    for (what, spoil) in spoilt {
        let mut r = good();
        spoil(&mut r);
        assert!(r.verdict().is_err(), "{what} goes unseen");
    }
}

impl Ring {
    /// What `to` saw of `by`.
    fn seen(&mut self, to: usize, by: usize) -> &mut Vec<Told> {
        let id = self.id(by);
        self.f[to].seen.get_mut(&id).expect("saw it")
    }
}

/// A seed plays the same fight every time, to the datagram, so that one that fails can be run again and looked into: with a
/// line dead among others that are not, deaths, one who quits, one who joins again and one who walks out of sight.
#[test]
fn a_seed_plays_the_same_fight_every_time() {
    let play = || {
        let mut r = Ring::new(&mixed(5), net(100, 100, 0.05), 971);
        r.max_hp = 200;
        for f in &mut r.f {
            f.hp = 200;
        }
        let mut plan = brawl(5, 971, 2, 3);
        plan.extend([(1_000, Act::Cut { who: Some(0), dead: true }), (3_000, Act::Cut { who: Some(0), dead: false })]);
        plan.sort_by_key(|p| p.0);
        let half = plan.partition_point(|p| p.0 < 5_000);
        r.play(&plan[..half]);
        r.quit(4, false);
        r.rejoin(1);
        r.f[3].at.pos[0] += 5_000.0;
        r.run(3_000);
        r.f[3].at.pos[0] -= 5_000.0;
        let rest: Vec<_> = plan[half..].iter().map(|p| (p.0 - 5_000, p.1)).collect();
        r.play(&rest);
        r.run(LONGEST_MS);
        let all: Vec<_> = r.f.iter().map(|f| format!("{:?} {:?} {:?} {:?}", f.met, f.seen, f.hurts, f.died)).collect();
        (r.w.net.sent, r.w.net.lost, r.down, all)
    };
    let first = play();
    for _ in 0..3 {
        assert!(play() == first, "another fight with the same seed");
    }
}

/// Lines that go dead for two seconds in the middle of a fight (the attacker's, the victim's, everyone's), and a network that
/// stops for 300 ms every second and then hands everything over at once: nothing is lost, nothing comes twice.
#[test]
fn a_blackout_or_a_burst_loses_nothing() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 100, 0.05), net(200, 200, 0.05), net(300, 300, 0.15)] {
        for cut in [Some(Some(0)), Some(Some(1)), Some(None), None] {
            for stall in [None, Some((1_000, 300))] {
                cases.push((3, cond, cut, stall));
            }
        }
        cases.extend([2, 8, 32].map(|n| (n, cond, Some(None), Some((1_000, 300)))));
    }
    all_good(&cases, |k, &(n, cond, cut, stall)| {
        let mut r = Ring::new(&mixed(n), cond, 201 + k as u64);
        r.w.net.stall = stall;
        let mut plan = brawl(n, 201 + k as u64, 2, 2);
        if let Some(who) = cut {
            plan.extend([(1_500, Act::Cut { who, dead: true }), (3_500, Act::Cut { who, dead: false })]);
            plan.sort_by_key(|p| p.0);
        }
        r.play(&plan);
        r.settle();
        r.verdict().map_err(|e| format!("{n} fighters, {}, cut {cut:?}, stall {stall:?}: {e}", name(&cond)))
    });
}

/// Fighters who die, get up again `respawn_ms` later and go on fighting, over and over; `cut`: whose line goes dead for two
/// seconds now and then.
fn over_and_over(games: &[Game], cond: Conditions, seed: u64, respawn_ms: u64, cut: Option<usize>) -> Result<(), String> {
    let mut r = Ring::new(games, cond, seed);
    r.max_hp = 200;
    for f in &mut r.f {
        f.hp = 200;
    }
    r.run(2_000);
    r.all_in()?;
    r.respawn_ms = respawn_ms;
    let mut plan = brawl(games.len(), seed, 3, 3);
    if cut.is_some() {
        for t in [2_000, 8_000, 14_000] {
            plan.extend([(t, Act::Cut { who: cut, dead: true }), (t + 2_000, Act::Cut { who: cut, dead: false })]);
        }
        plan.sort_by_key(|p| p.0);
    }
    r.play(&plan);
    r.settle();
    let deaths: usize = r.f.iter().map(|f| f.died.len()).sum();
    assert!(deaths > 2, "someone has to die for this: {deaths}");
    r.verdict().map_err(|e| format!("{}, back after {respawn_ms} ms, cut {cut:?}: {e}", name(&cond)))
}

/// Fighters die and get up again while the other does not stop: a hit thrown at the old body never hurts the new life, however
/// late it comes, and one thrown at the new life always does.
#[test]
fn a_hit_never_follows_its_victim_into_the_next_life() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 50, 0.05), net(200, 200, 0.05), net(300, 300, 0.15)] {
        for cut in [None, Some(0), Some(1)] {
            cases.push((cond, cut));
        }
    }
    // Among today's games and older ones, 5 s after: what is late by more than that is gone with its session.
    let of = |k: usize| [mixed(3), vec![Game::Lives, Game::Clips, Game::Moves]][k % 2].clone();
    all_good(&cases, |k, &(cond, cut)| over_and_over(&of(k), cond, 301 + k as u64, 5_000, cut));
}

/// The same when every hit says which life it was thrown at: at once too, and with a line dead as they die.
#[test]
fn a_hit_that_says_its_life_hurts_no_other() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 50, 0.05), net(200, 200, 0.05), net(300, 300, 0.15)] {
        for respawn_ms in [20, 500, 2_000] {
            for cut in [None, Some(0), Some(1)] {
                cases.push((cond, respawn_ms, cut));
            }
        }
    }
    all_good(&cases, |k, &(cond, respawn_ms, cut)| over_and_over(&[Game::Lives; 3], cond, 331 + k as u64, respawn_ms, cut));
}

/// A hit at a player whom the server knows dead hurts no one, and one that was lost on its way as they died is not sent
/// again: neither waits for their next life.
#[test]
fn the_dead_take_no_hits() {
    let mut r = Ring::new(&[Game::Plain; 2], net(50, 0, 0.0), 961);
    let victim = r.id(1);
    let dies = |r: &mut Ring| r.f[1].alive_at = Some(r.w.now + 60);

    r.act(Act::Cut { who: Some(1), dead: true });
    r.land(0, victim);
    r.run(100); // lost: it goes again 200 ms after
    r.act(Act::Cut { who: Some(1), dead: false });
    dies(&mut r);
    r.run(1_000);
    assert_eq!(r.f[1].hurts, [], "sent again");

    dies(&mut r);
    r.run(40);
    r.land(0, victim); // to its game they still stand there
    r.run(1_000);
    assert_eq!(r.f[1].hurts, [], "thrown at a body");

    r.land(0, victim);
    r.run(200);
    assert_eq!(r.f[1].hurts.len(), 1, "the living take theirs");
}

/// Nor one that the scripts still had when the news of the death came: the server takes in all that waits for it, and only
/// then do the scripts get the hits.
#[test]
fn the_dead_take_no_hits_from_the_scripts() {
    let mut r = Ring::new(&[Game::Plain; 2], net(50, 0, 0.0), 962);
    assert!(r.scripted);
    let victim = r.id(1);
    r.land(0, victim);
    r.f[1].alive_at = Some(r.w.now + 60); // dies in the same frame, and is back before a hurt can be there
    r.run(1_000);
    assert_eq!(r.f[1].hurts, [], "their next life took it");

    r.land(0, victim);
    r.run(200);
    assert_eq!(r.f[1].hurts.len(), 1, "the living take theirs");
}

/// How a fighter goes in the middle of a fight.
#[derive(Clone, Copy, Debug, PartialEq)]
enum Goes {
    /// It quits.
    Quits,
    /// Its game crashes: no goodbye.
    Crashes,
    /// Its game joins again on the same socket: a new session of the same address.
    Rejoins,
    /// Its line is dead: after 8 s of silence its game joins again, on the same socket, and then the line is back.
    Loses,
}

/// A fighter quits, crashes, joins again or loses its line in the middle of a fight, and goes on fighting under a new id:
/// nothing of the old one hurts anybody or is seen of the new one, and nothing of the new one is lost.
#[test]
fn who_comes_back_brings_nothing_along() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 100, 0.05), net(200, 200, 0.05), net(300, 300, 0.15)] {
        for goes in [Goes::Quits, Goes::Crashes, Goes::Rejoins, Goes::Loses] {
            for game in [Game::Clips, Game::Moves] {
                cases.push((cond, goes, game));
            }
        }
    }
    all_good(&cases, |k, &(cond, goes, game)| {
        let seed = 401 + k as u64;
        let mut r = Ring::new(&[game, Game::Clips, Game::Clips], cond, seed);
        r.play(&brawl(3, seed, 1, 2));
        // In the middle of the next one.
        let second = brawl(3, seed + 1_000, 2, 2);
        let cut = second.partition_point(|p| p.0 < 1_300);
        r.play(&second[..cut]);
        let old = r.id(0);
        let who = match goes {
            Goes::Rejoins => {
                r.rejoin(0);
                0
            }
            Goes::Loses => {
                r.act(Act::Cut { who: Some(0), dead: true });
                let start = r.w.now;
                r.play(&brawl(3, seed + 500, 2, 2));
                r.run((start + 8_000).saturating_sub(r.w.now));
                r.rejoin(0);
                r.run(1_500);
                r.act(Act::Cut { who: Some(0), dead: false });
                0
            }
            _ => {
                r.quit(0, goes == Goes::Quits);
                let i = r.join(game);
                r.start(i, 0);
                i
            }
        };
        let rest: Vec<_> = second[cut..].iter().map(|p| (p.0 - 1_300, p.1)).collect();
        r.play(&rest);
        let case = format!("{}, {goes:?}, {game:?}", name(&cond));
        r.all_in().map_err(|e| format!("{case}: {e}"))?;
        assert_ne!(r.id(who), old);
        // Another fight, with the one who came back.
        let mut third = brawl(3, seed + 2_000, 2, 3);
        for (_, a) in &mut third {
            let (Act::Blow { who: a, to: b, .. } | Act::Lands { who: a, to: b } | Act::Stops { who: a, to: b }) = a else { continue };
            for x in [a, b] {
                *x = if *x == 0 { who } else { *x };
            }
        }
        r.play(&third);
        r.settle();
        let still = r.here().into_iter().filter(|&i| r.w.cl[i].remotes.contains_key(&old)).collect::<Vec<_>>();
        if !still.is_empty() {
            return Err(format!("{case}: {still:?} still see the one who left"));
        }
        r.verdict().map_err(|e| format!("{case}: {e}"))
    });
}

/// Who quits in the middle of a fight is gone at once, not after the 20 s that a silent one is waited for.
#[test]
fn a_goodbye_is_taken_at_once() {
    let mut r = Ring::new(&[Game::Clips; 2], net(50, 0, 0.0), 971);
    let (quitter, other) = (r.id(0), r.id(1));
    r.tell(0, 1, other, 5);
    r.run(200);
    r.quit(0, true);
    r.run(200);
    assert!(!r.w.cl[1].remotes.contains_key(&quitter));
}

/// Who comes in while two fight sees them fight at once, not when they next say so (up to 4 s later), and only then their
/// next blows; who comes when it is over sees no fight.
#[test]
fn who_comes_late_sees_the_fight_that_goes_on() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 100, 0.05), net(300, 300, 0.15)] {
        for wait in [0, 900, 1_700, 2_600, 3_500] {
            cases.push((cond, wait));
        }
    }
    all_good(&cases, |k, &(cond, wait)| {
        // One flight with the fighter itself; a datagram lost makes it a resend later.
        let soon = if cond.loss > 0.0 { 1_000 } else { 50 };
        let mut r = Ring::new(&[Game::Clips, Game::Plain, Game::Clips, Game::Clips], cond, 501 + k as u64);
        // Two pairs: P0 and P1 stand guard, P2 and P3 stopped fighting long ago.
        for (who, to) in [(0, 1), (1, 0), (2, 3), (3, 2)] {
            r.act(Act::Blow { who, to, mv: 5 });
        }
        r.run(500);
        r.act(Act::Stops { who: 2, to: 3 });
        r.act(Act::Stops { who: 3, to: 2 });
        r.run(4_000 + wait);
        let late = r.join(Game::Clips);
        let (p0, p1) = (r.id(0), r.id(1));
        let start = r.w.now;
        while r.w.now < start + 12_000 && !(r.f[late].seen.contains_key(&p0) && r.f[late].seen.contains_key(&p1)) {
            r.frame();
        }
        let mut slow = Vec::new();
        for id in [p0, p1] {
            let (met, seen) = (r.f[late].met[&id], r.f[late].seen.get(&id).and_then(|s| s.first()));
            match seen {
                Some(s) if s.0 - met <= soon => {
                    // The copy's clock has just started: an event of long ago would be dropped.
                    let old = (s.0 as u32).wrapping_sub(s.1) as i32;
                    if old >= TOO_LATE_MS as i32 {
                        slow.push(format!("id {id}: told as {old} ms old"));
                    }
                }
                Some(s) => slow.push(format!("id {id}: {} ms after it was seen", s.0 - met)),
                None => slow.push(format!("id {id}: never")),
            }
        }
        r.act(Act::Blow { who: 0, to: 1, mv: 9 });
        r.run(300);
        r.act(Act::Stops { who: 0, to: 1 });
        r.act(Act::Stops { who: 1, to: 0 });
        r.all_in()?;
        r.settle();
        let ghosts: Vec<_> = [2, 3].into_iter().filter(|&i| r.f[late].seen.contains_key(&r.id(i))).collect();
        if !ghosts.is_empty() {
            slow.push(format!("a fight that is over is seen: {ghosts:?}"));
        }
        if let Err(e) = r.verdict() {
            slow.push(e);
        }
        if slow.is_empty() { Ok(()) } else { Err(format!("{}, {wait} ms on: {}", name(&cond), slow.join("; "))) }
    });
}

/// Who walks off in the middle of a fight and comes back sees it as it is by then: going on, or not at all.
#[test]
fn who_comes_back_into_sight_sees_the_fight_as_it_is() {
    let mut cases = Vec::new();
    for cond in [net(0, 0, 0.0), net(100, 100, 0.05), net(300, 300, 0.15)] {
        cases.extend([(cond, false), (cond, true)]);
    }
    all_good(&cases, |k, &(cond, over)| {
        let mut r = Ring::new(&[Game::Clips; 3], cond, 531 + k as u64);
        let (by, at) = (r.id(0), r.f[2].at);
        r.act(Act::Blow { who: 0, to: 1, mv: 5 });
        r.run(1_000);
        let until = |r: &mut Ring, sees: bool| {
            let end = r.w.now + 10_000;
            while r.w.now < end && r.w.cl[2].remotes.contains_key(&by) != sees {
                r.frame();
            }
            assert_eq!(r.w.cl[2].remotes.contains_key(&by), sees, "{}", name(&cond));
        };
        r.f[2].at.pos[0] += 5_000.0;
        until(&mut r, false);
        r.act(if over { Act::Stops { who: 0, to: 1 } } else { Act::Blow { who: 0, to: 1, mv: 6 } });
        r.run(2_000);
        let before = r.f[2].seen[&by].len();
        r.f[2].at = at;
        until(&mut r, true);
        r.run(if cond.loss > 0.0 { 1_000 } else { 50 });
        let after: Vec<_> = r.f[2].seen[&by][before..].iter().filter_map(|m| read_melee(&m.2)).map(|m| (m.0, m.1, m.4)).collect();
        let goes_on = after.first() == Some(&(1, r.id(1), 0));
        if if over { after.is_empty() } else { goes_on } { Ok(()) } else { Err(format!("{}, over {over}: {after:?}", name(&cond))) }
    });
}

/// Hits both ways between P0 and P1, one every 150 ms, for `ms`; what came of them after `from`: how many each took of the
/// other, and how many were told at them.
fn trade(r: &mut Ring, ms: u64) -> [(usize, usize); 2] {
    let ids = [r.id(0), r.id(1)];
    let start = r.w.now;
    while r.w.now < start + ms {
        if (r.w.now - start) % 150 == 0 {
            for i in 0..2 {
                r.tell(i, 1, ids[1 - i], 3);
                r.land(i, ids[1 - i]);
            }
        }
        r.frame();
    }
    r.run(LONGEST_MS);
    [0, 1].map(|i| {
        let told = r.voices[&ids[1 - i]].hits.iter().filter(|h| h.when >= start).count();
        let first = r.voices[&ids[1 - i]].hits.iter().find(|h| h.when >= start).map_or(u64::MAX, |h| h.when);
        (r.f[i].hurts.iter().filter(|h| h.when >= first).count(), told)
    })
}

/// Who may hurt whom, changed in the middle of a fight: from the change on no hit passes, one way or the other, and when it
/// is allowed again every one does. The blows are seen all the while: only the damage is the rule's.
#[test]
fn the_pvp_rule_holds_both_ways_while_it_changes() {
    let nets = [net(0, 0, 0.0), net(100, 100, 0.05), net(300, 300, 0.15)];
    all_good(&nets, |k, cond| {
        let seed = 601 + k as u64;
        let ring = |rule: Rule| Ring::with(Config { pvp: rule, ..Config::default() }, &mixed(3), *cond, seed);
        let mut bad = Vec::new();
        let mut want = |what: &str, got: [(usize, usize); 2], pass: bool| {
            if got.iter().any(|g| g.1 == 0 || g.0 != if pass { g.1 } else { 0 }) {
                bad.push(format!("{}: {what}: {got:?} (taken, thrown)", name(cond)));
            }
        };

        // On: hits pass. Who hurt someone may not hide, so /passive changes nothing for two minutes.
        let mut r = ring(Rule::On);
        want("on", trade(&mut r, 3_000), true);
        let (a, b) = (r.id(0), r.id(1));
        r.w.core.pvp_command(b, "/passive");
        want("on, /passive in the middle of it", trade(&mut r, 3_000), true);
        r.run(130_000);
        r.w.core.pvp_command(b, "/passive");
        want("on, one is passive", trade(&mut r, 3_000), false);
        r.w.core.pvp_command(b, "/pvp");
        want("on, passive for 30 s more", trade(&mut r, 3_000), false);
        r.run(31_000);
        want("on, both active again", trade(&mut r, 3_000), true);

        // Teams: mates cannot hurt each other, from the moment they are.
        let mut r = ring(Rule::Teams);
        want("teams, in none", trade(&mut r, 2_000), true);
        r.w.core.pvp_command(a, "/team 1");
        want("teams, one in a team", trade(&mut r, 2_000), true);
        r.w.core.pvp_command(b, "/team 1");
        want("teams, mates", trade(&mut r, 2_000), false);
        r.w.core.pvp_command(a, "/team 2");
        want("teams, rivals", trade(&mut r, 2_000), true);

        // Opt-in: not before both asked for it, and 30 s after.
        let mut r = ring(Rule::OptIn);
        want("opt-in, no one asked", trade(&mut r, 2_000), false);
        r.w.core.pvp_command(a, "/pvp");
        r.run(31_000);
        want("opt-in, one asked", trade(&mut r, 2_000), false);
        r.w.core.pvp_command(b, "/pvp");
        want("opt-in, the other has just asked", trade(&mut r, 2_000), false);
        r.run(31_000);
        want("opt-in, both did", trade(&mut r, 2_000), true);

        let mut r = ring(Rule::Off);
        want("off", trade(&mut r, 2_000), false);
        let seen = r.f[2].seen.values().map(Vec::len).sum::<usize>();
        if seen < 26 {
            want(&format!("the blows are not seen: {seen}"), [(0, 1); 2], true);
        }
        if bad.is_empty() { Ok(()) } else { Err(bad.join("\n")) }
    });
}

/// The change comes in the middle of a run of hits, not between two: what the server had judged before it still hurts, what
/// reaches it after does not, both ways.
#[test]
fn hits_stop_the_moment_the_rule_says_so() {
    let nets = [net(0, 0, 0.0), net(100, 100, 0.05), net(300, 300, 0.15)];
    all_good(&nets, |k, cond| {
        let mut r = Ring::with(Config { pvp: Rule::Teams, ..Config::default() }, &mixed(2), *cond, 651 + k as u64);
        let ids = [r.id(0), r.id(1)];
        r.w.core.pvp_command(ids[0], "/team 3");
        let start = r.w.now;
        let mut changed = 0;
        while r.w.now < start + 6_000 {
            if (r.w.now - start) % 150 == 0 {
                (0..2).for_each(|i| r.land(i, ids[1 - i]));
            }
            if r.w.now == start + 3_000 {
                changed = r.w.now;
                r.w.core.pvp_command(ids[1], "/team 3");
            }
            r.frame();
        }
        r.run(LONGEST_MS);
        for i in 0..2 {
            let thrown = &r.voices[&ids[1 - i]].hits;
            let taken = r.f[i].hurts.len();
            // In order: what was taken is what was thrown first.
            let before = thrown.iter().filter(|h| h.when + LONGEST_MS / 2 < changed).count();
            let could = thrown.iter().filter(|h| h.when < changed).count();
            let same = r.f[i].hurts.iter().zip(thrown).all(|(a, b)| a.damage == b.damage);
            if !same || taken < before || taken > could {
                return Err(format!("{}: P{i} took {taken} of {} (at least {before}, at most {could}; in order {same})", name(cond), thrown.len()));
            }
        }
        Ok(())
    });
}

/// Who is sent three megabytes of a resource's files in the middle of a fight takes each hit behind what is already on its way
/// and the rest of the file half sent, not behind them all (3 to 30 s). The limits are twice the slowest hit of sixty seeds.
#[test]
fn hits_do_not_wait_for_files() {
    let nets = [(net(0, 0, 0.0), 250), (net(50, 0, 0.0), 600), (net(100, 100, 0.05), 3_400), (net(200, 0, 0.05), 4_000)];
    all_good(&nets, |k, (cond, longest)| {
        let mut r = Ring::new(&[Game::Clips; 2], *cond, 851 + k as u64);
        let victim = r.id(1);
        r.w.cl[1].send_blob(blob::KIND_HELLO_SCRIPTS, &[]);
        r.run(2_000);
        for _ in 0..30 {
            r.w.core.send_blob(victim as i32, blob::KIND_FILE, &[7; 100_000]);
        }
        r.play(&brawl(2, 851 + k as u64, 2, 3));
        let files = |r: &Ring| r.w.cl[1].blobs.iter().filter(|b| b.0 == blob::KIND_FILE && b.1.len() == 100_000).count();
        let end = r.w.now + 60_000;
        while files(&r) < 30 && r.w.now < end {
            r.frame();
        }
        r.settle();
        let max = r.hurt_delays().last().copied();
        if files(&r) < 30 || max.is_none_or(|m| m > *longest) {
            return Err(format!("{}: {} of 30 files, a hit waited {max:?} ms", name(cond), files(&r)));
        }
        r.verdict().map_err(|e| format!("{}: {e}", name(cond)))
    });
}

/// A hit goes on to its victim as soon as the scripts have had it (here a frame of 10 ms after it came), not at the next tick.
#[test]
fn hits_do_not_wait_for_the_tick() {
    let slowest = |scripted: bool| {
        let mut r = Ring::new(&[Game::Clips; 2], net(0, 0, 0.0), 881);
        r.scripted = scripted;
        r.w.core.script_damage = scripted;
        r.play(&brawl(2, 881, 2, 3));
        r.settle();
        assert_eq!(r.verdict(), Ok(()));
        r.hurt_delays().last().copied()
    };
    assert_eq!((slowest(false), slowest(true)), (Some(20), Some(30)));
}

/// The fastest a player fights, for a minute (a move every 250 ms, a hit at most every 450), and what waited out an eight
/// second silence of their line, the longest a game sits through before it joins again: every blow and every hit passes.
#[test]
fn the_fastest_combos_pass() {
    let nets = [net(0, 0, 0.0), net(100, 100, 0.05), net(300, 300, 0.15)];
    all_good(&nets, |k, cond| {
        let mut r = Ring::new(&mixed(2), *cond, 701 + k as u64);
        let mut plan = Vec::new();
        for (who, to) in [(0, 1), (1, 0)] {
            plan.extend((0..240).map(|n| (n * 250, Act::Blow { who, to, mv: 1 + (n / 2) as u32 % 7 })));
            plan.extend((0..133).map(|n| (n * 450 + 120, Act::Lands { who, to })));
        }
        plan.extend([(20_000, Act::Cut { who: Some(0), dead: true }), (28_000, Act::Cut { who: Some(0), dead: false })]);
        plan.extend([(60_000, Act::Stops { who: 0, to: 1 }), (60_000, Act::Stops { who: 1, to: 0 })]);
        plan.sort_by_key(|p| p.0);
        r.play(&plan);
        r.settle();
        r.verdict().map_err(|e| format!("{}: {e}", name(cond)))
    });
}

/// A client that tells a thousand blows and a thousand hits a second: the others are not told them all, a real fight beside it
/// is seen as well as ever and loses nothing, and the end of its own fight still comes, last.
#[test]
fn a_flood_of_blows_is_stopped() {
    for cond in [net(0, 0, 0.0), net(100, 50, 0.0)] {
        let mut r = Ring::new(&[Game::Clips; 4], cond, 801);
        let start = r.w.now;
        let mut plan = brawl(2, 801, 2, 3);
        plan.extend((0..10_000).flat_map(|t| [(t, Act::Blow { who: 2, to: 3, mv: 7 }), (t, Act::Lands { who: 2, to: 3 })]));
        plan.push((10_000, Act::Stops { who: 2, to: 3 }));
        plan.sort_by_key(|p| p.0);
        r.play(&plan);
        // The flooder's own line is seconds behind by now.
        r.run(10_000);
        let (seen, hurts) = (&r.f[3].seen[&r.id(2)], &r.f[3].hurts);
        // So many at once, and 20 a second until the last one came (combat.rs); the end is never refused.
        let allowed = |burst: u64, last: u64| (burst + (last - start) / 50 + 1) as usize;
        let end = seen.last().and_then(|m| Some((m.0, read_melee(&m.2)?.0)));
        assert_eq!(end.map(|e| e.1), Some(0), "{}: the end of the fight comes, last", name(&cond));
        assert!(seen.len() <= allowed(40, end.unwrap().0), "{}: {} of 10000 blows passed", name(&cond), seen.len());
        assert!(hurts.len() <= allowed(30, hurts.last().unwrap().when), "{}: {} of 10000 hits hurt", name(&cond), hurts.len());
        // The two beside it.
        for (a, b) in [(0, 1), (1, 0)] {
            let (told, seen) = (&r.voices[&r.id(a)], &r.f[b]);
            assert_eq!(seen.seen[&r.id(a)].len(), told.melee.len(), "{}: P{a}'s blows", name(&cond));
            assert_eq!(seen.hurts.len(), told.hits.len(), "{}: P{a}'s hits", name(&cond));
        }
        let p95 = percentile(&r.delays_of(&[0, 1]), 95);
        assert!(p95 <= 2 * (cond.delay_ms + cond.jitter_ms) as u32 + 100, "{}: p95 {p95} ms", name(&cond));
    }
}

/// What a move says is where it always was: a game from before the clips, or from before the moves, reads the front of the
/// longer message and gets the same fight.
#[test]
fn an_older_game_reads_a_newer_blow() {
    let new = Game::Clips.melee(1, 0x1234, 0xDEAD_BEEF);
    assert_eq!(new.len(), 31);
    assert_eq!(new[..27], Game::Moves.melee(1, 0x1234, 0xDEAD_BEEF)[..]);
    assert_eq!(new[..23], Game::Plain.melee(1, 0x1234, 0xDEAD_BEEF)[..]);
    assert_eq!(read_melee(&new), read_melee(&new[..27]));
    assert_eq!(read_melee(&new[..23]).map(|m| (m.0, m.1, m.2, m.4)), Some((1, 0x1234, FISTS, 0)));
    // The end, and a fight said again, from a game that always says the move: none.
    for phase in [0, 1] {
        assert_eq!(read_melee(&Game::Clips.melee(phase, 7, 0)), read_melee(&Game::Moves.melee(phase, 7, 0)));
    }
}

/// The server knows how far a player is however far that is (a round trip over the 200 ms an item waits for its first ack):
/// to the millisecond when nothing is lost, and else too far by one such wait at most.
#[test]
fn a_far_player_has_a_ping_too() {
    let mut said = Vec::new();
    for delay in [20, 60, 100, 150, 200, 300] {
        for loss in [0.0, 0.05] {
            let mut r = Ring::new(&mixed(3), net(delay, 0, loss), 901);
            r.play(&brawl(3, 901, 2, 3));
            r.settle();
            let pings: Vec<i64> = (0..3).map(|i| r.w.core.player_ping(r.id(i))).collect();
            said.push((delay, loss, pings));
        }
    }
    let wrong = |delay: u64, loss: f64, ping: i64| !(0..=if loss > 0.0 { 200 } else { 0 }).contains(&(ping - 2 * delay as i64));
    let bad: Vec<_> = said.iter().filter(|(d, loss, p)| p.iter().any(|&p| wrong(*d, *loss, p))).collect();
    assert!(bad.is_empty(), "(one way, loss, what the server says of three players): {bad:?}");
}

fn percentile(sorted: &[u32], p: usize) -> u32 {
    sorted.get((sorted.len() * p / 100).min(sorted.len().saturating_sub(1))).copied().unwrap_or(0)
}

/// How long told to delivered takes over each network, and what else a fight costs there.
#[test]
#[ignore = "prints a table"]
fn fight_table() {
    println!("fighters | network | blows told | delivered | order | blow p50 | p95 | max | over 2 s | hits told | taken | hit p50 | p95 | per player: datagrams/s up | down | KB/s down | verdict");
    for n in [2, 3, 8, 32] {
        let (fights, combos) = if n == 32 { (1, 3) } else { (6, 3) };
        let rows = each(&networks(), |k, cond| {
            let mut r = Ring::new(&vec![Game::Clips; n], *cond, 1 + k as u64);
            let (t0, sent0, down0, bytes0) = (r.w.now, r.w.net.sent, r.w.to_clients, r.down);
            r.play(&brawl(n, 1 + k as u64, fights, combos));
            r.settle();
            let (d, h) = (r.delays_of(&(0..n).collect::<Vec<_>>()), r.hurt_delays());
            let told: usize = r.voices.values().map(|v| v.melee.len()).sum();
            let hits: usize = r.voices.values().map(|v| v.hits.len()).sum();
            let secs = (r.w.now - t0) as f64 / 1_000.0;
            let down = r.w.to_clients - down0;
            let up = r.w.net.sent - sent0 - down;
            let late = d.iter().filter(|&&d| d > TOO_LATE_MS).count();
            let verdict = r.verdict();
            format!(
                "{n} | {} | {told} | {} of {} | {} | {} | {} | {} | {late} | {hits} | {} | {} | {} | {:.0} | {:.0} | {:.2} | {}",
                name(cond),
                d.len(),
                told * (n - 1),
                if verdict.is_ok() { "as told" } else { "see verdict" },
                percentile(&d, 50),
                percentile(&d, 95),
                d.last().copied().unwrap_or(0),
                h.len(),
                percentile(&h, 50),
                percentile(&h, 95),
                up as f64 / secs / n as f64,
                down as f64 / secs / n as f64,
                (r.down - bytes0) as f64 / 1_000.0 / secs / n as f64,
                verdict.map_or_else(|e| e, |()| "ok".into())
            )
        });
        for row in rows {
            println!("{row}");
        }
    }
}

/// A hit from an address that never joined hurts no one.
#[test]
fn a_stranger_has_no_part_in_a_fight() {
    let mut r = Ring::new(&[Game::Clips; 2], net(0, 0, 0.0), 951);
    let (a, b) = (r.id(0), r.id(1));
    let mut c = Client::new("Stranger");
    c.send_blob(blob::KIND_HIT, &blob::hit(b, 50, FISTS));
    let now = r.w.now;
    for d in c.tick(now) {
        // Everything but its HELLO: it never joined.
        if vimp_proto::Msg::hello_version(&d).is_none() {
            r.w.core.on_datagram(addr(9), &d, now);
        }
    }
    r.run(500);
    assert!(r.f[1].hurts.is_empty() && r.f[0].hurts.is_empty());
    assert_eq!((r.w.core.player_count(), r.w.core.player_ping(a) >= 0), (2, true));
}
