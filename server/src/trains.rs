//! K7: the game's trains, the same for everyone near (blob::KIND_HELLO_TRAINS, KIND_TRAINS). Every game tells where its
//! trains are; each player gets those of one other, the lowest id within FOLLOW_M of them, and their game puts its own
//! there. The lowest id of a place gets nobody's, so its game's are the ones everyone sees. Ids only go down from one to
//! the one it follows, so a row of players each near the next all end at the same one.

use vimp_proto::blob;

/// A player follows another within this of them, and goes on until RELEASE_M: trains do not jump at the edge.
pub const FOLLOW_M: f32 = 1500.0;
pub const RELEASE_M: f32 = 1700.0;
/// How often it is worked out again whom a player follows.
const LOOK_MS: u64 = 1000;
/// KIND_TRAINS taken from one player in a second (a game sends 4).
const PER_S: u32 = 8;

#[derive(Default)]
pub struct TrainSync {
    /// Said KIND_HELLO_TRAINS.
    pub on: bool,
    follows: Option<u16>,
    look_at: u64,
    window: (u64, u32),
}

/// Whom a player at `at` follows: `others` are the players with a lower id in its bucket who share trains.
fn whom(at: [f32; 3], now_follows: Option<u16>, others: impl Iterator<Item = (u16, [f32; 3])>) -> Option<u16> {
    others
        .filter(|(id, p)| {
            let reach = if now_follows == Some(*id) { RELEASE_M } else { FOLLOW_M };
            (0..3).map(|k| (p[k] - at[k]).powi(2)).sum::<f32>() <= reach * reach
        })
        .map(|o| o.0)
        .min()
}

impl super::Core {
    pub(super) fn on_trains(&mut self, id: u16, body: &[u8]) {
        let now = self.now;
        let Some(p) = self.players.get_mut(&id).filter(|p| p.trains.on) else { return };
        if now.saturating_sub(p.trains.window.0) >= 1000 {
            p.trains.window = (now, 0);
        }
        if p.trains.window.1 >= PER_S || blob::read_trains(body).is_none() {
            return;
        }
        p.trains.window.1 += 1;
        let bucket = p.bucket;
        let mut out = id.to_le_bytes().to_vec();
        out.extend_from_slice(body);
        let near: Vec<u16> = self.players.iter().filter(|(q, x)| **q > id && x.trains.on && x.bucket == bucket).map(|(q, _)| *q).collect();
        for q in near {
            if self.trains_followed(q, now) == Some(id) {
                self.blob_to(q, blob::KIND_TRAINS, &out);
            }
        }
    }

    fn trains_followed(&mut self, id: u16, now: u64) -> Option<u16> {
        let p = self.players.get(&id)?;
        if p.trains.look_at > now {
            return p.trains.follows;
        }
        let at = self.player_pos(id)?;
        let others = self.players.iter().filter(|(q, x)| **q < id && x.trains.on && x.bucket == p.bucket);
        let whom = whom(at, p.trains.follows, others.filter_map(|(q, _)| Some((*q, self.player_pos(*q)?))));
        let t = &mut self.players.get_mut(&id)?.trains;
        t.look_at = now + LOOK_MS;
        t.follows = whom;
        whom
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn the_lowest_id_near_is_followed_and_kept_a_little_further() {
        let at = |x: f32| [x, 0.0, 0.0];
        assert_eq!(whom(at(0.0), None, [(3, at(100.0)), (1, at(1400.0)), (2, at(10.0))].into_iter()), Some(1));
        assert_eq!(whom(at(0.0), None, [(1, at(1600.0)), (2, at(10.0))].into_iter()), Some(2));
        assert_eq!(whom(at(0.0), Some(1), [(1, at(1600.0)), (2, at(10.0))].into_iter()), Some(1));
        assert_eq!(whom(at(0.0), Some(1), [(1, at(1800.0))].into_iter()), None);
    }
}
