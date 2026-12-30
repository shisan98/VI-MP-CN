//! Sanity limits for shots and hits.
//!
//! Whether a bullet hit somebody is decided in the shooter's game, and the server has no way to check it. What the
//! server can do is refuse the impossible: more shots than any weapon fires, targets out of any weapon's reach,
//! coordinates that are not numbers, and damage no single hit deals. Everything here is plain arithmetic on what the
//! client claimed; the caller owns the players, their buckets and the counters.
//!
//! All times are server milliseconds.

use vimp_proto::read_melee;

/// Shots a second a player may keep up.
pub const SHOT_RATE: f64 = 20.0;
/// Shots a player may send at once after a pause.
pub const SHOT_BURST: f64 = 30.0;
/// Hits a second a player may keep up.
pub const HIT_RATE: f64 = 20.0;
/// Hits a player may report at once after a pause. A shotgun reports one for each target.
pub const HIT_BURST: f64 = 30.0;
/// Blows (EVENT_MELEE) a second a player may keep up. A game tells each move as it starts: the fastest hands make about
/// four a second.
pub const BLOW_RATE: f64 = 20.0;
/// Blows a player may tell at once after a pause: all its game told while its line was dead (8 s of it at most: after that
/// the game joins again).
pub const BLOW_BURST: f64 = 40.0;
/// How long a fight goes on for a player who hears no more of it: their copy of the fighter stops then. (A game says again
/// that its player is fighting every 4 s.)
pub const FIGHT_LASTS_MS: u64 = 8_000;
/// Farthest point from the shooter a shot may be aimed at, in metres.
pub const SHOT_TARGET_RANGE_M: f32 = 1500.0;
/// Farthest apart shooter and victim may be, in metres.
pub const HIT_RANGE_M: f32 = 1000.0;
/// Most damage a single hit may do. A player has about 200 health.
pub const DAMAGE_CAP: u16 = 250;

/// A rate limiter: a store of units that refills with time and that each action takes one from.
#[derive(Clone, Debug)]
pub struct Bucket {
    units: f64,
    /// Latest time seen, or `None` until the first `take`.
    clock_ms: Option<u64>,
}

impl Bucket {
    /// A full bucket.
    pub fn new(burst: f64) -> Self {
        Self { units: burst, clock_ms: None }
    }

    /// Spends one unit, or returns false if there is not a whole one left.
    ///
    /// Units come back at `rate` a second, never above `burst`. The clock only moves forward: a `now_ms` in the past
    /// refills nothing, and the time it went back over is not paid a second time later.
    pub fn take(&mut self, now_ms: u64, rate: f64, burst: f64) -> bool {
        let clock_ms = self.clock_ms.unwrap_or(now_ms);
        let elapsed_ms = now_ms.saturating_sub(clock_ms);
        self.clock_ms = Some(clock_ms.max(now_ms));
        self.units = (self.units + elapsed_ms as f64 * rate / 1000.0).min(burst);

        let allowed = self.units >= 1.0;
        if allowed {
            self.units -= 1.0;
        }
        allowed
    }
}

/// The fight a player tells the others of: its blows, limited, and always its end.
#[derive(Clone, Debug)]
pub struct Fight {
    budget: Bucket,
    /// The last event passed on, and when, of a fight whose end was not.
    told: Option<(u64, Vec<u8>)>,
}

impl Default for Fight {
    fn default() -> Self {
        Self { budget: Bucket::new(BLOW_BURST), told: None }
    }
}

impl Fight {
    /// Whether `event`, an EVENT_MELEE of the player (`melee`), may be passed on. One that cannot be read may not.
    ///
    /// The end of a fight the others know of always passes, or their copies would fight on after it.
    pub fn judge(&mut self, event: &[u8], now_ms: u64) -> bool {
        let Some((phase, ..)) = read_melee(event) else { return false };
        let ends = phase == 0 && self.told.is_some();
        let passes = ends || self.budget.take(now_ms, BLOW_RATE, BLOW_BURST);
        if passes {
            self.told = (phase != 0).then(|| (now_ms, event.to_vec()));
        }
        passes
    }

    /// The EVENT_MELEE for a player who comes to see this one now: the fight that goes on, with whom and with what, but not
    /// the move it was last told with, which is over. `None` when there is no fight.
    pub fn goes_on(&self, now_ms: u64) -> Option<Vec<u8>> {
        let (at, event) = self.told.as_ref()?;
        if now_ms.saturating_sub(*at) > FIGHT_LASTS_MS {
            return None;
        }
        let mut event = event.clone();
        // The move and its clips are the last eight bytes, in the games that send them.
        event.iter_mut().skip(23).take(8).for_each(|b| *b = 0);
        Some(event)
    }
}

/// Straight-line distance between two points.
pub fn dist(a: [f32; 3], b: [f32; 3]) -> f32 {
    // Squared in f64, so that far away points do not overflow.
    let squared: f64 = a.iter().zip(b).map(|(&p, q)| (f64::from(p) - f64::from(q)).powi(2)).sum();
    squared.sqrt() as f32
}

/// True if the points are at most `range` apart. False when either holds something that is not a number.
fn within(a: [f32; 3], b: [f32; 3], range: f32) -> bool {
    dist(a, b) <= range
}

/// What happened to the shots and hits the server was asked to pass on.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct CombatStats {
    pub shots_relayed: u64,
    pub shots_dropped: u64,
    /// Moves told and ends of fights (EVENT_MELEE).
    pub blows_relayed: u64,
    pub blows_dropped: u64,
    pub hits_delivered: u64,
    pub hits_dropped: u64,
    /// Hits a script cancelled.
    pub hits_canceled: u64,
    /// Hits whose damage was cut to [`DAMAGE_CAP`].
    pub damage_capped: u64,
    /// Hits on shared non-player people, passed to the game of the player who owns them.
    pub npc_hits_delivered: u64,
    pub npc_hits_dropped: u64,
}

/// Whether a shot may be passed on to the other players.
///
/// `aim` is the point the shot went to, `None` if it could not be read. `shooter` is where the server has the
/// shooter, `None` if it does not know yet, and then the range is not checked. Only a shot that is otherwise fine
/// spends from `budget`.
pub fn judge_shot(aim: Option<[f32; 3]>, shooter: Option<[f32; 3]>, budget: &mut Bucket, now_ms: u64) -> bool {
    let Some(aim) = aim else { return false };
    aim.iter().all(|c| c.is_finite())
        && shooter.is_none_or(|shooter| within(shooter, aim, SHOT_TARGET_RANGE_M))
        && budget.take(now_ms, SHOT_RATE, SHOT_BURST)
}

/// A hit as the shooter's game reported it, with the positions the server knows.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct HitClaim {
    pub damage: u16,
    /// Where the shooter is, if known.
    pub from: Option<[f32; 3]>,
    /// Where the victim is, if known.
    pub to: Option<[f32; 3]>,
}

/// The damage an accepted hit does.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Verdict {
    pub damage: u16,
    /// The claim asked for more than [`DAMAGE_CAP`].
    pub capped: bool,
}

/// The damage to deliver for a hit, or `None` if the hit is refused.
///
/// The range is checked only when both positions are known. Only a hit that is otherwise fine spends from `budget`.
pub fn judge_hit(claim: &HitClaim, budget: &mut Bucket, now_ms: u64) -> Option<Verdict> {
    if claim.damage == 0 {
        return None;
    }
    if let (Some(from), Some(to)) = (claim.from, claim.to) {
        if !within(from, to, HIT_RANGE_M) {
            return None;
        }
    }
    budget.take(now_ms, HIT_RATE, HIT_BURST).then(|| Verdict {
        damage: claim.damage.min(DAMAGE_CAP),
        capped: claim.damage > DAMAGE_CAP,
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    const ORIGIN: [f32; 3] = [0.0; 3];
    const NOT_FINITE: [f32; 3] = [f32::NAN, f32::INFINITY, f32::NEG_INFINITY];

    /// How many units can be taken at `now_ms` before the bucket refuses.
    fn drain(bucket: &mut Bucket, now_ms: u64, rate: f64, burst: f64) -> usize {
        (0..1000).take_while(|_| bucket.take(now_ms, rate, burst)).count()
    }

    fn blow(phase: u8) -> Vec<u8> {
        vimp_proto::melee(phase, 7, 0, ORIGIN, 9)
    }

    fn hit(damage: u16, from: Option<[f32; 3]>, to: Option<[f32; 3]>) -> HitClaim {
        HitClaim { damage, from, to }
    }

    #[test]
    fn bucket_starts_full_and_its_clock_starts_at_the_first_take() {
        let mut bucket = Bucket::new(3.0);
        assert_eq!(drain(&mut bucket, 9_000_000, 1.0, 3.0), 3);
        assert!(!bucket.take(9_000_999, 1.0, 3.0));
        assert!(bucket.take(9_001_000, 1.0, 3.0));

        // The time before the first take gives nothing, even if the burst has grown since.
        assert_eq!(drain(&mut Bucket::new(1.0), 9_000_000, 1.0, 5.0), 1);
    }

    #[test]
    fn bucket_refills_at_the_rate_up_to_the_burst() {
        let mut bucket = Bucket::new(10.0);
        assert_eq!(drain(&mut bucket, 0, 4.0, 10.0), 10);
        assert_eq!(drain(&mut bucket, 500, 4.0, 10.0), 2);
        assert_eq!(drain(&mut bucket, 3_600_000, 4.0, 10.0), 10);
        assert_eq!(drain(&mut bucket, u64::MAX, 4.0, 10.0), 10);
    }

    #[test]
    fn bucket_keeps_fractions_of_a_unit() {
        let mut bucket = Bucket::new(1.0);
        assert!(bucket.take(0, 2.0, 1.0));
        assert!(!bucket.take(250, 2.0, 1.0));
        assert!(bucket.take(500, 2.0, 1.0));
    }

    #[test]
    fn bucket_with_less_than_one_unit_refuses() {
        assert!(!Bucket::new(0.9).take(0, 0.0, 0.9));
        assert!(!Bucket::new(0.0).take(0, 5.0, 0.0));
    }

    #[test]
    fn bucket_gives_nothing_for_a_clock_that_goes_back() {
        let mut bucket = Bucket::new(2.0);
        assert_eq!(drain(&mut bucket, 10_000, 1.0, 2.0), 2);
        assert!(!bucket.take(0, 1.0, 2.0));
        // Coming back to a time already counted must not count it again.
        assert!(!bucket.take(10_000, 1.0, 2.0));
        assert!(bucket.take(11_000, 1.0, 2.0));
    }

    #[test]
    fn bucket_still_spends_what_it_has_when_the_clock_goes_back() {
        let mut bucket = Bucket::new(2.0);
        assert!(bucket.take(10_000, 1.0, 2.0));
        assert!(bucket.take(5_000, 1.0, 2.0));
        assert!(!bucket.take(5_000, 1.0, 2.0));
    }

    #[test]
    fn blows_are_limited_and_the_end_of_a_fight_is_not() {
        let mut fight = Fight::default();
        assert!(!fight.judge(&[1, 0], 0), "what cannot be read is no blow");
        let mut told = |phase, now_ms| (0..1000).filter(|_| fight.judge(&blow(phase), now_ms)).count();
        assert_eq!(told(1, 1_000), 40);
        // The end of the fight passes with nothing left to spend, once.
        assert_eq!(told(0, 1_000), 1);
        assert_eq!(told(1, 1_000), 0);
        assert_eq!(told(1, 2_000), 20);
        assert_eq!(told(0, 2_000), 1);
        assert_eq!(told(1, 60_000), 40);
    }

    #[test]
    fn a_fight_goes_on_until_its_end_or_a_long_silence() {
        let mut fight = Fight::default();
        assert_eq!(fight.goes_on(0), None);
        // As told, but the move: whatever the age of the game, it is as long as it was.
        let still = vimp_proto::melee(1, 7, 0, ORIGIN, 0);
        for more in [&[][..], &[9, 0, 0, 0], &[9, 0, 0, 0, 5, 5, 5, 5]] {
            assert!(fight.judge(&[&still[..], more].concat(), 1_000));
            assert_eq!(fight.goes_on(1_000), Some([&still[..], &vec![0; more.len()]].concat()));
        }
        assert!(fight.goes_on(1_000 + FIGHT_LASTS_MS).is_some());
        assert_eq!(fight.goes_on(1_001 + FIGHT_LASTS_MS), None);
        assert!(fight.judge(&blow(1), 20_000));
        assert!(fight.judge(&blow(0), 20_100));
        assert_eq!(fight.goes_on(20_100), None);
    }

    #[test]
    fn the_fastest_hands_never_reach_the_limit() {
        let mut fight = Fight::default();
        // Four moves a second for a minute, then what eight seconds of silence held back, and on.
        assert!((0..240).all(|n| fight.judge(&blow(1), n * 250)));
        assert!((0..34).all(|_| fight.judge(&blow(1), 68_000)));
        assert!((1..240).all(|n| fight.judge(&blow(1), 68_000 + n * 250)));
    }

    #[test]
    fn dist_is_a_straight_line() {
        assert_eq!(dist([1.0, 2.0, 3.0], [1.0, 2.0, 3.0]), 0.0);
        assert_eq!(dist([1.0, 1.0, 1.0], [3.0, 4.0, 7.0]), 7.0);
        assert_eq!(dist([-3.0, 0.0, 0.0], [0.0, 0.0, -4.0]), 5.0);
        assert_eq!(dist([1e30, 0.0, 0.0], ORIGIN), 1e30);
    }

    #[test]
    fn stats_start_at_zero() {
        let stats = CombatStats::default();
        assert_eq!(stats.shots_relayed + stats.shots_dropped + stats.hits_delivered + stats.hits_dropped, 0);
        assert_eq!(stats.hits_canceled + stats.damage_capped + stats.npc_hits_delivered + stats.npc_hits_dropped, 0);
    }

    #[test]
    fn shot_needs_a_readable_finite_aim() {
        let mut budget = Bucket::new(SHOT_BURST);
        assert!(!judge_shot(None, Some(ORIGIN), &mut budget, 0));
        assert!(!judge_shot(None, None, &mut budget, 0));
        for axis in 0..3 {
            for bad in NOT_FINITE {
                let mut aim = ORIGIN;
                aim[axis] = bad;
                assert!(!judge_shot(Some(aim), Some(ORIGIN), &mut budget, 0));
                assert!(!judge_shot(Some(aim), None, &mut budget, 0));
            }
        }
        assert!(judge_shot(Some(ORIGIN), Some(ORIGIN), &mut budget, 0));
    }

    #[test]
    fn shot_range_is_inclusive_and_needs_the_shooter() {
        let mut budget = Bucket::new(SHOT_BURST);
        let edge = Some([0.0, SHOT_TARGET_RANGE_M, 0.0]);
        let beyond = Some([0.0, SHOT_TARGET_RANGE_M + 0.1, 0.0]);
        assert!(judge_shot(edge, Some(ORIGIN), &mut budget, 0));
        assert!(!judge_shot(beyond, Some(ORIGIN), &mut budget, 0));
        assert!(judge_shot(beyond, None, &mut budget, 0));
        assert!(!judge_shot(edge, Some([f32::NAN; 3]), &mut budget, 0));
    }

    #[test]
    fn shots_are_limited_to_the_burst_and_then_the_rate() {
        let mut budget = Bucket::new(SHOT_BURST);
        let mut fired = |now_ms| (0..100).filter(|_| judge_shot(Some(ORIGIN), None, &mut budget, now_ms)).count();
        assert_eq!(fired(1_000), 30);
        assert_eq!(fired(2_000), 20);
        assert_eq!(fired(60_000), 30);
    }

    #[test]
    fn refused_shots_spend_nothing() {
        let mut budget = Bucket::new(SHOT_BURST);
        for _ in 0..100 {
            assert!(!judge_shot(None, None, &mut budget, 0));
            assert!(!judge_shot(Some([f32::NAN; 3]), None, &mut budget, 0));
            assert!(!judge_shot(Some([9_999.0; 3]), Some(ORIGIN), &mut budget, 0));
        }
        assert_eq!(drain(&mut budget, 0, SHOT_RATE, SHOT_BURST), 30);
    }

    #[test]
    fn hit_damage_is_cut_to_the_cap() {
        let mut budget = Bucket::new(HIT_BURST);
        let mut judge = |damage| judge_hit(&hit(damage, Some(ORIGIN), Some(ORIGIN)), &mut budget, 0);
        assert_eq!(judge(0), None);
        assert_eq!(judge(1), Some(Verdict { damage: 1, capped: false }));
        assert_eq!(judge(DAMAGE_CAP), Some(Verdict { damage: DAMAGE_CAP, capped: false }));
        assert_eq!(judge(DAMAGE_CAP + 1), Some(Verdict { damage: DAMAGE_CAP, capped: true }));
        assert_eq!(judge(u16::MAX), Some(Verdict { damage: DAMAGE_CAP, capped: true }));
    }

    #[test]
    fn hit_range_is_inclusive_and_needs_both_positions() {
        let mut budget = Bucket::new(HIT_BURST);
        let mut accepted = |from, to| judge_hit(&hit(10, from, to), &mut budget, 0).is_some();
        let beyond = Some([HIT_RANGE_M + 0.1, 0.0, 0.0]);
        assert!(accepted(Some(ORIGIN), Some([HIT_RANGE_M, 0.0, 0.0])));
        assert!(!accepted(Some(ORIGIN), beyond));
        assert!(!accepted(beyond, Some(ORIGIN)));
        assert!(accepted(None, beyond));
        assert!(accepted(beyond, None));
        assert!(accepted(None, None));
    }

    #[test]
    fn hit_between_positions_that_are_not_numbers_is_refused() {
        let mut budget = Bucket::new(HIT_BURST);
        for bad in NOT_FINITE {
            let bad = Some([0.0, bad, 0.0]);
            assert_eq!(judge_hit(&hit(10, bad, Some(ORIGIN)), &mut budget, 0), None);
            assert_eq!(judge_hit(&hit(10, Some(ORIGIN), bad), &mut budget, 0), None);
            assert_eq!(judge_hit(&hit(10, bad, bad), &mut budget, 0), None);
        }
    }

    #[test]
    fn hits_are_limited_to_the_burst_and_then_the_rate() {
        let mut budget = Bucket::new(HIT_BURST);
        let claim = hit(10, None, None);
        let mut landed = |now_ms| (0..100).filter(|_| judge_hit(&claim, &mut budget, now_ms).is_some()).count();
        assert_eq!(landed(1_000), 30);
        assert_eq!(landed(2_000), 20);
        assert_eq!(landed(60_000), 30);
    }

    #[test]
    fn refused_hits_spend_nothing() {
        let mut budget = Bucket::new(HIT_BURST);
        for _ in 0..100 {
            assert_eq!(judge_hit(&hit(0, None, None), &mut budget, 0), None);
            assert_eq!(judge_hit(&hit(10, Some(ORIGIN), Some([9_999.0; 3])), &mut budget, 0), None);
        }
        assert_eq!(drain(&mut budget, 0, HIT_RATE, HIT_BURST), 30);
    }
}
