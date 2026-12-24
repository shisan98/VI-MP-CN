//! W6, X7: loose objects of the map that a player knocked over or pushed (blob::KIND_OBJ_MOVED; client/moved.h). Every
//! game has the same object at the same place of the map, so it is named by its model and that place, its home.
//!
//! The game that moves one says where it is, and the others in its routing bucket put theirs there: those near it while
//! it moves, all of them once it rests. The last place is kept for who comes later. One game at a time: while one moves
//! it, and for [`HOLD_MS`] after its last word, another that says something of it is told where it is instead.

use std::collections::{BTreeMap, VecDeque};

use crate::combat::{dist, Bucket};
use vimp_proto::blob::ObjMoved;

/// Kept in all; the ones first told longest ago go first.
pub const MAX_MOVED: usize = 1024;
/// An object farther than this from the player who moves it is refused (metres).
pub const REACH_M: f32 = 150.0;
/// ... and one farther than this from its home.
pub const AWAY_M: f32 = 500.0;
/// The same object: same model, homes this near.
pub const MATCH_M: f32 = 1.0;
pub const HOLD_MS: u64 = 1_500;
/// Messages a second from one player, and at once (a client sends 20; an outage's come together).
pub const RATE: f64 = 40.0;
pub const BURST: f64 = 200.0;

#[derive(Debug, Clone, Copy, PartialEq)]
struct Kept {
    m: ObjMoved,
    by: u16,
    at: u64,
}

#[derive(Debug, Clone, Copy, PartialEq)]
pub enum Verdict {
    /// Tell the others this.
    Tell(ObjMoved),
    /// Another player moves it: tell this one where it is.
    Theirs(ObjMoved),
    Refused,
}

type Place = (i32, u32);

#[derive(Debug, Default)]
pub struct Moved {
    /// By routing bucket and model.
    all: BTreeMap<Place, Vec<Kept>>,
    order: VecDeque<(Place, [f32; 3])>,
    limits: BTreeMap<u16, Bucket>,
    pub accepted: u64,
    pub refused: u64,
}

impl Moved {
    pub fn len(&self) -> usize {
        self.all.values().map(Vec::len).sum()
    }

    pub fn is_empty(&self) -> bool {
        self.all.is_empty()
    }

    /// Player `by`, at `at` in `bucket`, says where an object it moves is.
    pub fn report(&mut self, by: u16, at: Option<[f32; 3]>, bucket: i32, m: ObjMoved, now: u64) -> Verdict {
        let near = at.is_some_and(|p| dist(p, m.pos) <= REACH_M) && dist(m.home, m.pos) <= AWAY_M;
        if !self.limits.entry(by).or_insert_with(|| Bucket::new(BURST)).take(now, RATE, BURST) || !near {
            self.refused += 1;
            return Verdict::Refused;
        }
        let place = (bucket, m.model);
        let list = self.all.entry(place).or_default();
        if let Some(k) = list.iter_mut().find(|k| dist(k.m.home, m.home) <= MATCH_M) {
            if k.by != by && !k.m.rest && now.saturating_sub(k.at) < HOLD_MS {
                self.refused += 1;
                return Verdict::Theirs(k.m);
            }
            // Its home stays the one first told: two games may differ by a hair.
            *k = Kept { m: ObjMoved { home: k.m.home, ..m }, by, at: now };
            self.accepted += 1;
            return Verdict::Tell(k.m);
        }
        list.push(Kept { m, by, at: now });
        self.order.push_back((place, m.home));
        self.accepted += 1;
        if self.order.len() > MAX_MOVED {
            if let Some((p, home)) = self.order.pop_front() {
                if let Some(l) = self.all.get_mut(&p) {
                    l.retain(|k| k.m.home != home);
                    if l.is_empty() {
                        self.all.remove(&p);
                    }
                }
            }
        }
        Verdict::Tell(m)
    }

    /// Where the moved objects of a routing bucket are, for who comes into it.
    pub fn of(&self, bucket: i32) -> Vec<ObjMoved> {
        self.all.range((bucket, 0)..=(bucket, u32::MAX)).flat_map(|(_, l)| l.iter().map(|k| k.m)).collect()
    }

    /// A player left: what they were moving rests where it was last seen. Each with its routing bucket.
    pub fn forget(&mut self, player: u16) -> Vec<(i32, ObjMoved)> {
        self.limits.remove(&player);
        let mut out = Vec::new();
        for (p, l) in &mut self.all {
            for k in l.iter_mut().filter(|k| k.by == player && !k.m.rest) {
                k.m.rest = true;
                out.push((p.0, k.m));
            }
        }
        out
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn obj(home: f32, x: f32, rest: bool) -> ObjMoved {
        ObjMoved { model: 7, home: [home, 0.0, 0.0], rest, pos: [x, 0.0, 0.0], rot: [0.0; 3] }
    }
    const HERE: Option<[f32; 3]> = Some([0.0; 3]);

    #[test]
    fn one_player_at_a_time_moves_it() {
        let mut m = Moved::default();
        assert_eq!(m.report(1, HERE, 0, obj(5.0, 6.0, false), 100), Verdict::Tell(obj(5.0, 6.0, false)));
        assert_eq!(m.report(2, HERE, 0, obj(5.1, 9.0, false), 200), Verdict::Theirs(obj(5.0, 6.0, false)));
        assert_eq!(m.report(1, HERE, 0, obj(5.0, 7.0, true), 300), Verdict::Tell(obj(5.0, 7.0, true)));
        // At rest, anyone may move it, and it keeps its home.
        assert_eq!(m.report(2, HERE, 0, obj(5.1, 9.0, false), 400), Verdict::Tell(obj(5.0, 9.0, false)));
        // One that says no more loses it.
        assert_eq!(m.report(1, HERE, 0, obj(5.0, 10.0, false), 400 + HOLD_MS), Verdict::Tell(obj(5.0, 10.0, false)));
        assert_eq!(m.len(), 1);
        assert_eq!(m.report(1, HERE, 0, obj(8.0, 8.5, true), 3_000), Verdict::Tell(obj(8.0, 8.5, true)), "another one beside it");
        assert_eq!((m.of(0).len(), m.of(1).len()), (2, 0));
        assert_eq!(m.forget(1), [(0, obj(5.0, 10.0, true))]);
        assert!(m.forget(1).is_empty());
    }

    #[test]
    fn what_is_refused() {
        let mut m = Moved::default();
        assert_eq!(m.report(1, None, 0, obj(0.0, 1.0, false), 0), Verdict::Refused, "nobody knows where the player is");
        assert_eq!(m.report(1, HERE, 0, obj(150.0, REACH_M + 1.0, false), 0), Verdict::Refused);
        assert_eq!(m.report(1, HERE, 0, obj(AWAY_M + 1.0, 0.0, false), 0), Verdict::Refused);
        let took = (0..2 * BURST as usize).filter(|_| m.report(2, HERE, 0, obj(0.0, 1.0, false), 0) != Verdict::Refused).count();
        assert!((BURST as usize - 2..=BURST as usize).contains(&took), "{took}");
        for i in 0..MAX_MOVED + 10 {
            m.report(3, Some([3.0 * i as f32, 0.0, 0.0]), 0, obj(3.0 * i as f32, 3.0 * i as f32 + 1.0, true), 100_000 + 100 * i as u64);
        }
        assert_eq!(m.len(), MAX_MOVED, "the oldest go first");
    }
}
