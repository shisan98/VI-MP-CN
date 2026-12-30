//! `--pings`: players on different lines in one server, each remote drawn as `vimp.dll` draws it.
//!
//! The other runs give everyone the same line and draw every remote a delay behind. A game does not: it aims a car at
//! where its driver is *now*, carried past its newest pose (client/vimp.cpp `carTime`, client/interp.h `carryOn`), and
//! a person at their newest pose (`ahead_ms`). So how much a slow line costs, and what carrying copies further or less
//! far would change, is measured here. Playback never changes what goes over the network, so every `--play` variant is
//! drawn from the very same datagrams of one run.
//!
//! What is a copy of C++ code says which; keep them together.

use std::cmp::Reverse;
use std::collections::{BTreeMap, BinaryHeap, VecDeque};
use std::net::SocketAddr;

use vimp_proto::client::Client;
use vimp_proto::sim::Rng;
use vimp_proto::{blob, spin_wire, tdiff, Pose, Timeline, ENTITY_PLAYER, ENTITY_VEHICLE};
use vimp_server::{Config, Core};

use super::Opts;
use crate::net::{Link, Profile, OVERHEAD};

/// Everyone in and the clocks, delays and copies settled, before anything is counted (ms).
const SETTLE_MS: u64 = 10_000;
/// Within this the server passes on every pose (`entities::rate_interval_ms`); past it, 20 a second or fewer.
const NEAR_M: f32 = 50.0;
/// A frame that moved a copy this much more or less than its player moved: a step one can see.
const STEP_M: f32 = 0.10;
/// The claimed car's local number.
const CAR: u16 = 1000;

#[derive(Debug, Clone)]
pub struct Mix {
    /// Round trips (ms), dealt out to the players in turn.
    pub pings: Vec<u64>,
    /// Of the one-way time, in percent: each datagram takes up to this much more.
    pub jitter_pct: u64,
    /// Each way, in percent.
    pub loss_pct: f64,
    pub seeds: u64,
    pub plays: Vec<Play>,
    pub matrix: bool,
}

impl Default for Mix {
    fn default() -> Self {
        Mix { pings: Vec::new(), jitter_pct: 10, loss_pct: 1.0, seeds: 1, plays: Vec::new(), matrix: false }
    }
}

/// How remotes are drawn. The defaults are the game's (client/vimp.cpp `Config`, client/jitter.h `Params`).
#[derive(Debug, Clone, PartialEq)]
pub struct Play {
    pub name: String,
    /// delay_ms, delay_max_ms, and jitter.h's margin, percentile and window (poses).
    min_ms: f32,
    max_ms: f32,
    margin_ms: f32,
    pct: f32,
    window: usize,
    /// error_blend_ms
    blend_ms: f32,
    /// How far from the delayed time (0) to the present (1) a car is aimed. The game: 1.
    car_lead: f32,
    /// vimp_car_predict_ms
    predict_ms: i32,
    /// ahead_ms: a person on the move is aimed this much past the delayed time...
    ahead_ms: i32,
    /// ...but at most this far past their newest pose. The game: 0 (ahead_cap).
    past_ms: i32,
    /// ped_run_on_ms
    run_on_ms: i32,
}

impl Default for Play {
    fn default() -> Self {
        Play {
            name: "game".into(),
            min_ms: 70.0,
            max_ms: 400.0,
            margin_ms: 10.0,
            pct: 0.9,
            window: 60,
            blend_ms: 200.0,
            car_lead: 1.0,
            predict_ms: 300,
            ahead_ms: 500,
            past_ms: 0,
            run_on_ms: 150,
        }
    }
}

impl std::str::FromStr for Play {
    type Err = String;

    /// `game`, or what differs from it: `car_lead=0.5,predict_ms=200`.
    fn from_str(s: &str) -> Result<Play, String> {
        let mut p = Play::default();
        if s == "game" {
            return Ok(p);
        }
        for kv in s.split(',') {
            let (k, v) = kv.split_once('=').ok_or(format!("--play {kv}: key=value"))?;
            let f: f32 = v.parse().ok().filter(|f: &f32| f.is_finite() && *f >= 0.0).ok_or(format!("--play {kv}: a number, 0 or more"))?;
            match k {
                "delay_ms" => p.min_ms = f,
                "delay_max_ms" => p.max_ms = f,
                "margin_ms" => p.margin_ms = f,
                "pct" if f <= 1.0 => p.pct = f,
                "window" if f >= 5.0 => p.window = f as usize,
                "blend_ms" => p.blend_ms = f,
                "car_lead" if f <= 1.0 => p.car_lead = f,
                "predict_ms" => p.predict_ms = f as i32,
                "ahead_ms" => p.ahead_ms = f as i32,
                "past_ms" => p.past_ms = f as i32,
                "run_on_ms" => p.run_on_ms = f as i32,
                _ => return Err(format!("--play {kv}: no such key, or out of range")),
            }
        }
        if p.min_ms > p.max_ms {
            return Err(format!("--play {s}: delay_ms over delay_max_ms"));
        }
        p.name = s.replace(',', " ");
        Ok(p)
    }
}

type V2 = [f32; 2];

/// From `p` to the nearest point between `a` and `b`.
fn to_segment(p: V2, a: V2, b: V2) -> f32 {
    let (d, q) = ([b[0] - a[0], b[1] - a[1]], [p[0] - a[0], p[1] - a[1]]);
    let k = ((q[0] * d[0] + q[1] * d[1]) / (d[0] * d[0] + d[1] * d[1]).max(1e-9)).clamp(0.0, 1.0);
    len([q[0] - k * d[0], q[1] - k * d[1]])
}

fn len(v: V2) -> f32 {
    v[0].hypot(v[1])
}

// ---- where the players really are ----

/// One millisecond of a player's way.
#[derive(Debug, Clone, Copy)]
struct At {
    pos: V2,
    vel: V2,
    /// Heading rate (rad/s), a car's.
    spin: f32,
}

/// A drive through town, a new mind every 1 to 4 s: a speed up to 100 km/h, straight on or a bend (up to 7 m/s^2 across),
/// speeding up at up to 4 m/s^2 and braking at 3 to 8. Within about 100 m of the middle, so cars keep meeting.
fn drive(rng: &mut Rng, ms: u64) -> Vec<At> {
    let dt = 0.001f64;
    let (a0, r0) = (rng.f() * std::f64::consts::TAU, 60.0 * rng.f().sqrt());
    let (mut x, mut y, mut h) = (r0 * a0.cos(), r0 * a0.sin(), rng.f() * std::f64::consts::TAU);
    let (mut v, mut acc, mut w) = (10.0f64, 0.0f64, 0.0f64);
    let (mut want_v, mut brake, mut curve, mut until) = (10.0f64, 5.0f64, 0.0f64, 0u64);
    (0..ms)
        .map(|t| {
            if t >= until {
                until = t + 1000 + rng.next_u64() % 3000;
                want_v = if rng.chance(0.12) { 0.0 } else { 5.0 + rng.f() * 22.8 };
                brake = 3.0 + rng.f() * 5.0;
                curve = if rng.chance(0.5) { 0.0 } else { (0.3 + 0.7 * rng.f()) * if rng.chance(0.5) { 1.0 } else { -1.0 } };
            }
            let grip = (7.0 / v.max(1.0)).min(0.9);
            let (mut to_v, mut to_w) = (want_v, curve * grip);
            if x.hypot(y) > 70.0 {
                // Out of town: slower, and round to the middle.
                let off = ((-y).atan2(-x) - h + std::f64::consts::PI).rem_euclid(std::f64::consts::TAU) - std::f64::consts::PI;
                to_v = want_v.clamp(6.0, 14.0);
                to_w = (off * 1.5).clamp(-grip, grip);
            }
            let to_a = ((to_v - v) * 2.0).clamp(-brake, 4.0);
            acc += (to_a - acc).clamp(-25.0 * dt, 25.0 * dt);
            w += (to_w - w).clamp(-2.5 * dt, 2.5 * dt);
            v = (v + acc * dt).max(0.0);
            let turning = if v < 0.5 { 0.0 } else { w };
            h += turning * dt;
            x += v * h.cos() * dt;
            y += v * h.sin() * dt;
            At { pos: [x as f32, y as f32], vel: [(v * h.cos()) as f32, (v * h.sin()) as f32], spin: turning as f32 }
        })
        .collect()
}

/// Someone on foot in a fight: every 0.4 to 2.5 s they stand, walk, run or sprint another way, there within ~0.4 s.
fn walk(rng: &mut Rng, ms: u64) -> Vec<At> {
    let dt = 0.001f64;
    let (a0, r0) = (rng.f() * std::f64::consts::TAU, 25.0 * rng.f().sqrt());
    let mut p = [r0 * a0.cos(), r0 * a0.sin()];
    let (mut v, mut want, mut until) = ([0.0f64; 2], [0.0f64; 2], 0u64);
    (0..ms)
        .map(|t| {
            if t >= until {
                until = t + 400 + rng.next_u64() % 2100;
                let speed = [0.0, 1.5, 4.0, 6.5][(rng.next_u64() % 4) as usize];
                let way = if p[0].hypot(p[1]) > 30.0 { (-p[1]).atan2(-p[0]) } else { rng.f() * std::f64::consts::TAU };
                want = [speed * way.cos(), speed * way.sin()];
            }
            let (dx, dy) = (want[0] - v[0], want[1] - v[1]);
            let k = (15.0 * dt / dx.hypot(dy).max(1e-9)).min(1.0);
            v = [v[0] + dx * k, v[1] + dy * k];
            p = [p[0] + v[0] * dt, p[1] + v[1] * dt];
            At { pos: [p[0] as f32, p[1] as f32], vel: [v[0] as f32, v[1] as f32], spin: 0.0 }
        })
        .collect()
}

// ---- client/interp.h ----

const MAX_TURN_RATE: f32 = 3.0;
const MAX_TURN: f32 = 1.5;
const CAR_BRAKE_S: f32 = 0.5;
const ACCEL_FADE_S: f32 = 0.4;

/// `forwardAccel`
fn forward_accel(older: V2, newer: V2, dt: f32) -> f32 {
    if !(0.06..=0.3).contains(&dt) {
        return 0.0;
    }
    let a = (len(newer) - len(older)) / dt;
    if a.abs() < 1.0 { 0.0 } else { a.clamp(-10.0, 8.0) }
}

/// `accelWay`: the part of its way and of its speed kept.
fn accel_way(speed: f32, accel: f32, dt: f32) -> (f32, f32) {
    if speed <= 0.5 || dt <= 0.0 || accel == 0.0 {
        return (1.0, 1.0);
    }
    let mut t = dt.min(ACCEL_FADE_S);
    let mut gained = accel * (t - t * t / (2.0 * ACCEL_FADE_S));
    if speed + gained <= 0.0 {
        t = ACCEL_FADE_S * (1.0 - (1.0 + 2.0 * speed / (accel * ACCEL_FADE_S)).max(0.0).sqrt());
        gained = -speed;
    }
    let way = accel * (t * t / 2.0 - t * t * t / (6.0 * ACCEL_FADE_S)) + gained * (dt - t);
    ((1.0 + way / (speed * dt)).max(0.0), (speed + gained) / speed)
}

/// `carryOn` (with `turnOn`): a car `dt` seconds past its newest pose.
fn carry_on(pos: V2, vel: V2, spin: f32, dt: f32, horizon: f32, accel: f32) -> (V2, V2) {
    let t = dt.min(horizon);
    let mut rate = if spin.is_finite() && spin.abs() <= MAX_TURN_RATE { spin } else { 0.0 };
    if (rate * t).abs() > MAX_TURN {
        rate = MAX_TURN.copysign(rate) / t;
    }
    let a = rate * t;
    let (s, c) = if a.abs() < 1e-4 { (t, 0.5 * rate * t * t) } else { (a.sin() / rate, (1.0 - a.cos()) / rate) };
    let (way, kv) = accel_way(len(vel), accel, t);
    let mut p = [pos[0] + (vel[0] * s - vel[1] * c) * way, pos[1] + (vel[0] * c + vel[1] * s) * way];
    let mut v = [(vel[0] * a.cos() - vel[1] * a.sin()) * kv, (vel[0] * a.sin() + vel[1] * a.cos()) * kv];
    if dt > horizon {
        let b = (dt - horizon).min(CAR_BRAKE_S);
        for k in 0..2 {
            p[k] += v[k] * (b - b * b / (2.0 * CAR_BRAKE_S));
            v[k] *= 1.0 - b / CAR_BRAKE_S;
        }
    }
    (p, v)
}

/// `pedCarry`: on at speed for half the horizon, then braking to a stop at its end.
fn ped_carry(pos: V2, vel: V2, dt: f32, horizon: f32) -> (V2, V2) {
    if horizon <= 0.0 {
        return (pos, [0.0; 2]);
    }
    let half = horizon * 0.5;
    let ease = ((dt - half) / half).clamp(0.0, 1.0);
    let d = dt.min(half) + half * ease * (1.0 - 0.5 * ease);
    ([pos[0] + d * vel[0], pos[1] + d * vel[1]], [vel[0] * (1.0 - ease), vel[1] * (1.0 - ease)])
}

/// `bendPull` (its driver's brake pedal is left out)
fn bend_pull(gap: f32, rate: f32, frame_ms: f32, age: i32, horizon: i32) -> f32 {
    const BASE: f32 = 4.0; // carPull
    if frame_ms > 50.0 || age < 0 || age >= horizon || gap >= 0.8 || !(0.05..=MAX_TURN_RATE).contains(&rate.abs()) {
        return BASE;
    }
    BASE + ((horizon - age) as f32 / 50.0).min(1.0) * (1.6 / gap.max(0.2) - BASE).max(0.0)
}

// ---- client/blend.h ----

#[derive(Debug, Default, Clone)]
struct Blend {
    off: V2,
    at: u64,
    prev: Option<(V2, V2, u64)>,
}

impl Blend {
    fn step(&mut self, pos: V2, vel: V2, now: u64, ms: f32, max: f32) -> V2 {
        if ms <= 0.0 {
            return pos;
        }
        let k = (1.0 - (now - self.at) as f32 / ms).max(0.0);
        let mut cur = [self.off[0] * k, self.off[1] * k];
        if let Some((p, v, t)) = self.prev {
            let dt = ((now - t) as f32 / 1000.0).min(0.1);
            let jump = [pos[0] - (p[0] + v[0] * dt), pos[1] - (p[1] + v[1] * dt)];
            if len(jump) > max {
                cur = [0.0; 2];
                self.off = cur;
            } else if len(jump) > 0.3 {
                cur = [cur[0] - jump[0], cur[1] - jump[1]];
                let n = len(cur);
                if n > max {
                    cur = [cur[0] * max / n, cur[1] * max / n];
                }
                self.off = cur;
                self.at = now;
            }
        }
        self.prev = Some((pos, vel, now));
        [pos[0] + cur[0], pos[1] + cur[1]]
    }
}

// ---- client/jitter.h ----

/// `senderInterval`
fn sender_interval(tl: &Timeline) -> f32 {
    let n = tl.len();
    if n < 6 {
        return 50.0;
    }
    let t: Vec<u32> = (n - n.min(21)..n).filter_map(|i| tl.nth(i)).map(|s| s.0).collect();
    let mut gaps: Vec<i32> = t.windows(2).map(|w| tdiff(w[1], w[0])).filter(|d| (1..500).contains(d)).collect();
    if gaps.len() < 4 {
        return 50.0;
    }
    gaps.sort_unstable();
    gaps[gaps.len() * 4 / 5].clamp(5, 250) as f32
}

/// `Lateness::target`
fn delay_target(late: &VecDeque<i32>, interval: f32, play: &Play) -> f32 {
    let mut v: Vec<i32> = late.iter().rev().take(play.window).copied().collect();
    if v.len() < 5 {
        return play.min_ms;
    }
    let i = (play.pct * (v.len() - 1) as f32 + 0.5) as usize;
    let p = *v.select_nth_unstable(i).1 as f32;
    (p + interval + play.margin_ms).clamp(play.min_ms, play.max_ms)
}

/// `ClockSlew`
#[derive(Debug, Default)]
struct Clock {
    offset: Option<f64>,
}

impl Clock {
    fn step(&mut self, want: f64, dt: f64) -> f64 {
        let o = match self.offset {
            Some(o) if (want - o).abs() <= 250.0 => o + (want - o).clamp(-dt.min(100.0) * 0.05, dt.min(100.0) * 0.05),
            _ => want,
        };
        self.offset = Some(o);
        o
    }
}

// ---- a copy, drawn one way ----

#[derive(Debug, Default)]
struct Copy {
    delay: Option<f32>,
    target: f32,
    seen: Option<(u32, usize)>,
    blend: Blend,
    /// A car's body and velocity: it is not put at the point it follows but driven there (`driveVehicle`).
    body: Option<(V2, V2)>,
    /// Drawn and true place at the last frame, and the time shown.
    last: Option<(V2, V2)>,
}

/// What a remote's poses say at `t`, with how far past the newest one that is (ms).
fn car_at(tl: &Timeline, spin: f32, t: u32, predict_ms: i32) -> Option<(V2, V2, i32)> {
    let (newest, last) = tl.nth(tl.len().checked_sub(1)?)?;
    let age = tdiff(t, newest);
    if age < 0 {
        let p = tl.at(t)?;
        return Some(([p.pos[0], p.pos[1]], [p.vel[0], p.vel[1]], age));
    }
    let vel = [last.vel[0], last.vel[1]];
    let back = |i: usize| tl.nth(i).filter(|s| tdiff(newest, s.0) >= 90);
    let accel = (0..tl.len() - 1).rev().find_map(back).map_or(0.0, |(at, p)| {
        forward_accel([p.vel[0], p.vel[1]], vel, tdiff(newest, at) as f32 / 1000.0)
    });
    let (p, v) = carry_on([last.pos[0], last.pos[1]], vel, spin, age as f32 / 1000.0, predict_ms as f32 / 1000.0, accel);
    Some((p, v, age))
}

fn foot_at(tl: &Timeline, t: u32, run_on_ms: i32) -> Option<(V2, V2)> {
    let (newest, last) = tl.nth(tl.len().checked_sub(1)?)?;
    let age = tdiff(t, newest);
    if age <= 0 {
        let p = tl.at(t)?;
        return Some(([p.pos[0], p.pos[1]], [p.vel[0], p.vel[1]]));
    }
    Some(ped_carry([last.pos[0], last.pos[1]], [last.vel[0], last.vel[1]], age as f32 / 1000.0, run_on_ms as f32 / 1000.0))
}

struct Drawn {
    at: V2,
    /// The time shown (shared clock).
    t: u32,
    /// The time it would show with a pose for every moment (a car held at its horizon has fallen behind it).
    due: u32,
    /// Past the newest pose it holds (ms, 0: between two).
    past: i32,
}

impl Copy {
    #[allow(clippy::too_many_arguments)] // one frame's state, called from one place
    fn draw(&mut self, tl: &Timeline, late: &(VecDeque<i32>, usize), spin: f32, car: bool, st: u32, now: u64, dt: f32, play: &Play) -> Option<Drawn> {
        let newest = tl.last_t()?;
        if self.seen != Some((newest, late.1)) {
            self.target = delay_target(&late.0, sender_interval(tl), play);
            self.seen = Some((newest, late.1));
        }
        let d = self.delay.map_or(self.target, |d| {
            if self.target > d { (d + dt * 0.15).min(self.target) } else { (d - dt * 0.03).max(self.target) }
        });
        self.delay = Some(d);
        let rt = st.wrapping_sub(d.round() as u32);
        if car {
            // carTime
            let due = rt.wrapping_add((d * play.car_lead).round() as u32);
            let mut t = due;
            let cap = newest.wrapping_add(play.predict_ms as u32);
            if tdiff(t, cap) > 0 {
                t = cap;
            }
            if tdiff(rt, t) > 0 {
                t = rt;
            }
            let (p, v, age) = car_at(tl, spin, t, play.predict_ms)?;
            let to = self.blend.step(p, v, now, play.blend_ms, 15.0);
            // driveVehicle: it has moved with the velocity given at the last frame; now it gets the pose's and a pull
            // towards its place, 12 m/s at most. 15 m off: put there.
            let (b, moving) = self.body.unwrap_or((to, v));
            let mut at = [b[0] + moving[0] * dt / 1000.0, b[1] + moving[1] * dt / 1000.0];
            let mut off = [to[0] - at[0], to[1] - at[1]];
            if self.body.is_none() || len(off) > 15.0 {
                (at, off) = (to, [0.0; 2]);
            }
            let gap = len(off);
            let pull = if len(v) > 2.0 { bend_pull(gap, spin, dt, age, play.predict_ms) } else { 4.0 };
            let k = pull.min(12.0 / gap.max(1e-6));
            self.body = Some((at, [v[0] + off[0] * k, v[1] + off[1] * k]));
            return Some(Drawn { at, t, due, past: age.max(0) });
        }
        let (p, v) = foot_at(tl, rt, play.run_on_ms)?;
        let mut at = self.blend.step(p, v, now, play.blend_ms, 8.0);
        let mut t = rt;
        if play.ahead_ms > 0 && len(v) > 1.0 {
            // ahead_ms, aheadRoom
            let room = tdiff(newest, rt) + if play.past_ms > 0 { play.past_ms.min(tdiff(st, newest).max(0)) } else { 0 };
            let ahead = rt.wrapping_add(room.clamp(0, play.ahead_ms) as u32);
            let (q, _) = foot_at(tl, ahead, play.run_on_ms)?;
            if len([q[0] - at[0], q[1] - at[1]]) < 8.0 {
                at = q;
                t = ahead;
            }
        }
        Some(Drawn { at, t, due: t, past: tdiff(t, newest).max(0) })
    }
}

// ---- what is counted ----

/// A histogram in hundredths, up to 40.
#[derive(Clone)]
struct Hist {
    n: u64,
    bins: Vec<u32>,
}

impl Hist {
    fn new() -> Hist {
        Hist { n: 0, bins: vec![0; 4001] }
    }

    fn add(&mut self, v: f32) {
        self.n += 1;
        self.bins[((v * 100.0) as usize).min(4000)] += 1;
    }

    fn merge(&mut self, o: &Hist) {
        self.n += o.n;
        self.bins.iter_mut().zip(&o.bins).for_each(|(a, b)| *a += b);
    }

    fn pct(&self, q: f64) -> f64 {
        let want = (self.n as f64 * q).max(1.0) as u64;
        let mut sum = 0;
        for (i, &b) in self.bins.iter().enumerate() {
            sum += u64::from(b);
            if sum >= want {
                return i as f64 / 100.0;
            }
        }
        f64::NAN
    }
}

#[derive(Clone)]
struct Cell {
    /// Drawn against where the player is now (m).
    off: Hist,
    /// Drawn against the nearest place its player was in the last half second (m): a wrong guess, not lateness.
    astray: Hist,
    /// A car: how much faster or slower than its driver's it moved over a frame (m/s). A person's legs smooth the point
    /// they are sent to, and no model of them is here: not counted.
    wobble: Hist,
    steps: u64,
    secs: f64,
    behind_ms: f64,
    past_ms: f64,
}

impl Cell {
    fn new() -> Cell {
        Cell { off: Hist::new(), astray: Hist::new(), wobble: Hist::new(), steps: 0, secs: 0.0, behind_ms: 0.0, past_ms: 0.0 }
    }

    fn merge(&mut self, o: &Cell) {
        self.off.merge(&o.off);
        self.astray.merge(&o.astray);
        self.wobble.merge(&o.wobble);
        self.steps += o.steps;
        self.secs += o.secs;
        self.behind_ms += o.behind_ms;
        self.past_ms += o.past_ms;
    }
}

/// (variant, a car, near, the drawn player's ping, the watching one's)
type Key = (usize, bool, bool, usize, usize);

pub struct Report {
    cells: BTreeMap<Key, Cell>,
    up_kbps: f64,
    down_kbps: f64,
}

impl Report {
    fn sum(&self, want: impl Fn(&Key) -> bool) -> Cell {
        let mut c = Cell::new();
        self.cells.iter().filter(|(k, _)| want(k)).for_each(|(_, v)| c.merge(v));
        c
    }
}

// ---- the run ----

/// On its way: when it arrives, its order among those sent, whose line, to the server, the bytes.
type Flying = Reverse<(u64, u64, usize, bool, Vec<u8>)>;

struct Player {
    cl: Client,
    up: Link,
    down: Link,
    car: bool,
    way: Vec<At>,
    skew: u64,
    next_frame: u64,
    frame_ms: f64,
    last_frame: u64,
    next_pose: f64,
    inbox: Vec<Vec<u8>>,
    joined: bool,
    clock: Clock,
    /// By the player whose game drives it, as g_lateness: the last ones, and how many came in all.
    late: BTreeMap<u16, (VecDeque<i32>, usize)>,
    views: BTreeMap<u16, (u64, Vec<Copy>)>,
}

fn addr(i: usize) -> SocketAddr {
    SocketAddr::from(([127, 0, 0, 1], 10_000 + i as u16))
}

/// The ping (its place in the list) and whether player `i` drives: every ping gets as many drivers as walkers.
fn role(i: usize, pings: usize) -> (usize, bool) {
    (i % pings, (i / pings).is_multiple_of(2))
}

pub fn run(opts: &Opts, mix: &Mix, seed: u64) -> Report {
    let n = opts.players;
    let total = SETTLE_MS + opts.secs * 1000;
    let mut rng = Rng::new(seed * 7919 + 1);
    let mut core = Core::new(Config {
        tick_hz: opts.tick,
        relay_instant: opts.instant,
        max: n,
        net_budget_kbps: 512,
        max_dgram_bytes: opts.max_dgram,
        worldsync: true,
        ..Config::default()
    });
    let mut pl: Vec<Player> = (0..n)
        .map(|i| {
            let (class, car) = role(i, mix.pings.len());
            let one_way = mix.pings[class] / 2;
            let line = Profile {
                name: "mixed",
                delay_ms: one_way,
                jitter_ms: one_way * mix.jitter_pct / 100,
                loss: mix.loss_pct / 100.0,
                duplicate: 0.0,
                burst_every_s: 0.0,
                burst_ms: 0,
                up_kbps: 0,
                down_kbps: 0,
            };
            let mut cl = Client::new(&format!("P{i}"));
            cl.set_rto(true, true);
            cl.max_dgram = opts.max_dgram;
            // Its own stream of chances, so the way it goes does not depend on the options measured.
            let mut own = Rng::new(seed * 104_729 + i as u64 * 31 + 7);
            Player {
                cl,
                up: Link::new(line, true, seed * 1000 + i as u64 * 2 + 1),
                down: Link::new(line, false, seed * 1000 + i as u64 * 2 + 2),
                car,
                way: if car { drive(&mut own, total + 1) } else { walk(&mut own, total + 1) },
                skew: 1_000_000 * (i as u64 + 1) + 37,
                next_frame: rng.next_u64() % 17,
                frame_ms: 1000.0 / (opts.fps.0 + rng.f() * (opts.fps.1 - opts.fps.0)),
                last_frame: 0,
                next_pose: 0.0,
                inbox: Vec::new(),
                joined: false,
                clock: Clock::default(),
                late: BTreeMap::new(),
                views: BTreeMap::new(),
            }
        })
        .collect();
    let mut report = Report { cells: BTreeMap::new(), up_kbps: 0.0, down_kbps: 0.0 };
    // Whose entity a net id is, and whether it is a car.
    let mut who: BTreeMap<u16, (usize, bool)> = BTreeMap::new();
    let mut flight: BinaryHeap<Flying> = BinaryHeap::new();
    let mut order = 0u64;
    let (mut up_bytes, mut down_bytes) = (0u64, 0u64);
    let window = mix.plays.iter().map(|p| p.window).max().unwrap_or(60);
    for now in 0..total {
        let measuring = now >= SETTLE_MS;
        while flight.peek().is_some_and(|Reverse(f)| f.0 <= now) {
            let Some(Reverse((_, _, i, to_server, b))) = flight.pop() else { break };
            if to_server {
                core.on_datagram(addr(i), &b, now);
            } else {
                pl[i].inbox.push(b); // read at its next frame, as the game does
            }
        }
        core.poll(now);
        let hz = u64::from(opts.tick.max(1));
        if now == 0 || now * hz / 1000 != (now - 1) * hz / 1000 {
            core.step(now);
        }
        for (a, b) in core.take_out() {
            let i = a.port() as usize - 10_000;
            if measuring {
                down_bytes += (b.len() + OVERHEAD) as u64;
            }
            for at in pl[i].down.send(now, b.len()) {
                order += 1;
                flight.push(Reverse((at, order, i, false, b.clone())));
            }
        }
        for i in 0..n {
            if now < pl[i].next_frame {
                continue;
            }
            let shake = (rng.f() - 0.5) * 4.0;
            let p = &mut pl[i];
            p.next_frame = now + (p.frame_ms + shake).max(5.0) as u64;
            let dt = (now - p.last_frame) as f32;
            p.last_frame = now;
            let l = now + p.skew;
            // The slewed clock, in the bench's time (an estimate without error is 0 off).
            let est = p.cl.server_now(l).map(|s| f64::from(tdiff(s, now as u32)));
            let clock = est.map(|e| now as u32 as f64 + p.clock.step(e, f64::from(dt)));
            for b in std::mem::take(&mut p.inbox) {
                let before: BTreeMap<u16, u32> = p.cl.remotes.iter().filter_map(|(id, r)| Some((*id, r.timeline.last_t()?))).collect();
                p.cl.on_datagram(&b, l);
                let Some(st) = clock else { continue };
                for (id, r) in &p.cl.remotes {
                    let Some(t) = r.timeline.last_t().filter(|t| before.get(id) != Some(t)) else { continue };
                    let e = p.late.entry(r.owner).or_default();
                    e.0.push_back(tdiff(st.round() as u32, t).clamp(-1000, 1000));
                    e.1 += 1;
                    if e.0.len() > window {
                        e.0.pop_front();
                    }
                }
            }
            if let Some(id) = p.cl.id {
                if !p.joined {
                    p.joined = true;
                    p.cl.hello_net(blob::NET_BATCH | blob::NET_QUANT | blob::NET_PACKED | blob::NET_TOKEN);
                    who.insert(id, (i, false));
                    if p.car {
                        p.cl.claim(CAR, ENTITY_VEHICLE);
                    }
                }
                let car = p.cl.mine.get(&CAR).copied();
                if let Some(net) = car {
                    who.insert(net, (i, true));
                }
                if now as f64 >= p.next_pose {
                    let every = 1000.0 / f64::from(opts.pose_hz);
                    p.next_pose = (p.next_pose + every).max(now as f64 + every / 2.0);
                    let a = p.way[now as usize];
                    let pose = Pose {
                        pos: [a.pos[0], a.pos[1], 0.0],
                        vel: [a.vel[0], a.vel[1], 0.0],
                        flags: if p.car { 1 << 5 } else { 0 },
                        ..Pose::default()
                    };
                    p.cl.send_move(id, pose, l);
                    if let Some(net) = car {
                        p.cl.send_vehicle_move(net, Pose { spin: Some([0.0, 0.0, a.spin]), flags: 0, ..pose }, l);
                    }
                }
            }
            for b in p.cl.tick(l) {
                if measuring {
                    up_bytes += (b.len() + OVERHEAD) as u64;
                }
                for at in p.up.send(now, b.len()) {
                    order += 1;
                    flight.push(Reverse((at, order, i, true, b.clone())));
                }
            }
            let Some(st) = clock else { continue };
            draw(&mut pl, i, &who, mix, st.round() as u32, now, dt, measuring, &mut report.cells);
        }
    }
    let per = 8.0 / 1000.0 / opts.secs as f64 / n as f64;
    report.up_kbps = up_bytes as f64 * per;
    report.down_kbps = down_bytes as f64 * per;
    let cars = who.values().filter(|w| w.1).count();
    assert!(pl.iter().all(|p| p.joined) && cars == pl.iter().filter(|p| p.car).count(), "not everyone is in, or a car is missing");
    if core.flood.moves_dropped > 0 {
        eprintln!("netbench: the anti-flood limits dropped {} MOVE", core.flood.moves_dropped);
    }
    report
}

/// Every remote player `i` sees (a driver by their car, not by the person in it), drawn each way.
#[allow(clippy::too_many_arguments)] // one frame's state, called from one place
fn draw(pl: &mut [Player], i: usize, who: &BTreeMap<u16, (usize, bool)>, mix: &Mix, st: u32, now: u64, dt: f32, measuring: bool, cells: &mut BTreeMap<Key, Cell>) {
    let mut views = std::mem::take(&mut pl[i].views);
    let ids: Vec<u16> = pl[i].cl.remotes.keys().copied().collect();
    views.retain(|id, _| pl[i].cl.remotes.contains_key(id));
    for id in ids {
        let Some(&(w, car)) = who.get(&id) else { continue };
        if w == i || pl[w].car != car {
            continue;
        }
        let Some(r) = pl[i].cl.remotes.get_mut(&id) else { continue };
        debug_assert_eq!(r.kind, if car { ENTITY_VEHICLE } else { ENTITY_PLAYER });
        r.timeline.hermite = true;
        let owner = r.owner;
        let r = &pl[i].cl.remotes[&id];
        let Some(late) = pl[i].late.get(&owner) else { continue };
        // The way it came, the last half second.
        let trail: Vec<V2> = (0..=20).map(|k| pl[w].way[(now as usize).saturating_sub(k * 25)].pos).collect();
        // The bench's timeline drops a car's spin (nothing else reads it): what the wire gave with that pose.
        let spin = r.timeline.last_t().map_or(0.0, |t| spin_wire([0.0, 0.0, pl[w].way[(t as usize).min(pl[w].way.len() - 1)].spin])[2]);
        let (born, copies) = views.entry(id).or_insert_with(|| (now, mix.plays.iter().map(|_| Copy::default()).collect()));
        let truth = pl[w].way[now as usize].pos;
        let me = pl[i].way[now as usize].pos;
        let near = len([truth[0] - me[0], truth[1] - me[1]]) <= NEAR_M;
        for (v, (copy, play)) in copies.iter_mut().zip(&mix.plays).enumerate() {
            let Some(d) = copy.draw(&r.timeline, late, spin, car, st, now, dt, play) else { continue };
            // Where its player was at the time due: a copy that is late but moves as they did does not wobble.
            let shown = pl[w].way[(d.due as usize).min(now as usize)].pos;
            let last = copy.last.replace((d.at, shown));
            let Some((was, was_shown)) = last else { continue };
            if !measuring || now < *born + 1000 || dt <= 0.0 {
                continue;
            }
            let c = cells.entry((v, car, near, w % mix.pings.len(), i % mix.pings.len())).or_insert_with(Cell::new);
            c.off.add(len([d.at[0] - truth[0], d.at[1] - truth[1]]));
            c.astray.add(trail.windows(2).map(|w| to_segment(d.at, w[0], w[1])).fold(f32::MAX, f32::min));
            if car {
                let slip = len([d.at[0] - was[0] - (shown[0] - was_shown[0]), d.at[1] - was[1] - (shown[1] - was_shown[1])]);
                c.wobble.add(slip * 1000.0 / dt);
                c.steps += u64::from(slip > STEP_M);
            }
            c.secs += f64::from(dt) / 1000.0;
            c.behind_ms += f64::from(tdiff(now as u32, d.t)) * f64::from(dt) / 1000.0;
            c.past_ms += f64::from(d.past) * f64::from(dt) / 1000.0;
        }
    }
    pl[i].views = views;
}

// ---- the tables ----

fn row(cells: &[String], csv: bool) {
    if csv {
        println!("{}", cells.join(","));
    } else {
        println!("| {} |", cells.join(" | "));
    }
}

fn head(names: &[&str], csv: bool) {
    row(&names.iter().map(|s| s.to_string()).collect::<Vec<_>>(), csv);
    if !csv {
        println!("|{}", " --- |".repeat(names.len()));
    }
}

pub fn report(opts: &Opts, mix: &Mix) {
    // One thread a seed, no more at a time than there are cores.
    let seeds: Vec<u64> = (opts.seed..opts.seed + mix.seeds).collect();
    let cores = std::thread::available_parallelism().map_or(1, |n| n.get());
    let mut runs: Vec<Report> = Vec::new();
    for some in seeds.chunks(cores) {
        std::thread::scope(|s| {
            let going: Vec<_> = some.iter().map(|&k| s.spawn(move || run(opts, mix, k))).collect();
            runs.extend(going.into_iter().map(|h| h.join().expect("a run failed")));
        });
    }
    let mean = |f: fn(&Report) -> f64| runs.iter().map(f).sum::<f64>() / runs.len() as f64;
    let (up, down) = (mean(|r| r.up_kbps), mean(|r| r.down_kbps));
    let all = |want: &dyn Fn(&Key) -> bool| {
        let mut c = Cell::new();
        runs.iter().for_each(|r| c.merge(&r.sum(want)));
        c
    };
    if !opts.csv {
        println!(
            "vimp-netbench --pings: {} players, pings {:?} ms, jitter {} %, loss {} %, {} poses/s, {} s, seeds {}-{}\n",
            opts.players, mix.pings, mix.jitter_pct, mix.loss_pct, opts.pose_hz, opts.secs, opts.seed, opts.seed + mix.seeds - 1
        );
    }
    head(
        &[
            "pose_hz", "play", "what", "within", "off_p50_m", "off_p95_m", "off_p95_seeds", "astray_p95_m", "wobble_p95", "steps_min", "behind_ms",
            "past_ms", "up_kbps", "down_kbps",
        ],
        opts.csv,
    );
    for (v, play) in mix.plays.iter().enumerate() {
        for (car, near) in [(true, true), (false, true), (true, false)] {
            let want = move |k: &Key| k.0 == v && k.1 == car && k.2 == near;
            let c = all(&want);
            let each: Vec<f64> = runs.iter().map(|r| r.sum(want).off.pct(0.95)).collect();
            let (lo, hi) = each.iter().fold((f64::MAX, f64::MIN), |(l, h), &x| (l.min(x), h.max(x)));
            row(
                &[
                    opts.pose_hz.to_string(),
                    play.name.clone(),
                    if car { "car" } else { "foot" }.into(),
                    if near { "50 m" } else { "farther" }.into(),
                    format!("{:.2}", c.off.pct(0.5)),
                    format!("{:.2}", c.off.pct(0.95)),
                    format!("{lo:.2}-{hi:.2}"),
                    format!("{:.2}", c.astray.pct(0.95)),
                    if car { format!("{:.2}", c.wobble.pct(0.95)) } else { "-".into() },
                    if car { format!("{:.1}", c.steps as f64 / c.secs * 60.0) } else { "-".into() },
                    format!("{:.0}", c.behind_ms / c.secs),
                    format!("{:.0}", c.past_ms / c.secs),
                    format!("{up:.0}"),
                    format!("{down:.0}"),
                ],
                opts.csv,
            );
        }
    }
    if !mix.matrix {
        return;
    }
    println!();
    head(&["pose_hz", "play", "what", "drawn_ping", "watching_ping", "off_p50_m", "off_p95_m", "astray_p95_m", "wobble_p95", "steps_min", "behind_ms", "past_ms"], opts.csv);
    for (v, play) in mix.plays.iter().enumerate() {
        for car in [true, false] {
            for (s, r) in (0..mix.pings.len()).flat_map(|s| (0..mix.pings.len()).map(move |r| (s, r))) {
                let c = all(&move |k: &Key| *k == (v, car, true, s, r));
                row(
                    &[
                        opts.pose_hz.to_string(),
                        play.name.clone(),
                        if car { "car" } else { "foot" }.into(),
                        mix.pings[s].to_string(),
                        mix.pings[r].to_string(),
                        format!("{:.2}", c.off.pct(0.5)),
                        format!("{:.2}", c.off.pct(0.95)),
                        format!("{:.2}", c.astray.pct(0.95)),
                        if car { format!("{:.2}", c.wobble.pct(0.95)) } else { "-".into() },
                        if car { format!("{:.1}", c.steps as f64 / c.secs * 60.0) } else { "-".into() },
                        format!("{:.0}", c.behind_ms / c.secs),
                        format!("{:.0}", c.past_ms / c.secs),
                    ],
                    opts.csv,
                );
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn mix(pings: &[u64], plays: &[&str]) -> Mix {
        Mix { pings: pings.to_vec(), plays: plays.iter().map(|p| p.parse().unwrap()).collect(), ..Mix::default() }
    }

    fn opts(players: usize) -> Opts {
        Opts { players, secs: 8, ..Opts::default() }
    }

    fn pair(r: &Report, v: usize, car: bool, s: usize, w: usize) -> Cell {
        r.sum(|k| k.0 == v && k.1 == car && k.3 == s && k.4 == w)
    }

    #[test]
    fn a_player_on_a_slow_line_is_drawn_further_off_and_only_on_that_line() {
        let r = run(&opts(12), &mix(&[20, 200], &["game"]), 1);
        let (fast, slow) = (pair(&r, 0, true, 0, 0), pair(&r, 0, true, 1, 1));
        let (fast_foot, slow_foot) = (pair(&r, 0, false, 0, 0), pair(&r, 0, false, 1, 1));
        assert!(fast.off.n > 1000 && slow.off.n > 1000);
        // 10 + 10 ms on the way, a pose every 33 and a frame to read it; then 100 + 100.
        let age = |c: &Cell| c.past_ms / c.secs;
        assert!((20.0..75.0).contains(&age(&fast)), "{}", age(&fast));
        assert!((200.0..260.0).contains(&age(&slow)), "{}", age(&slow));
        // A car is carried over that, a person is not.
        assert!(slow_foot.off.pct(0.95) > 2.0 * fast_foot.off.pct(0.95));
        assert!(slow.off.pct(0.95) > fast.off.pct(0.95) && slow.off.pct(0.95) < slow_foot.off.pct(0.95));
    }

    #[test]
    fn a_car_in_the_present_is_nearer_its_driver_than_one_drawn_a_delay_behind() {
        let r = run(&opts(12), &mix(&[100], &["game", "car_lead=0"]), 2);
        let (now, delayed) = (pair(&r, 0, true, 0, 0), pair(&r, 1, true, 0, 0));
        assert!(now.off.pct(0.5) < 0.5 * delayed.off.pct(0.5), "{} {}", now.off.pct(0.5), delayed.off.pct(0.5));
        assert!(now.behind_ms / now.secs < 5.0 && delayed.behind_ms / delayed.secs > 100.0);
        // Everyone was drawn from the same datagrams, so the people are the same both ways.
        assert_eq!(pair(&r, 0, false, 0, 0).off.bins, pair(&r, 1, false, 0, 0).off.bins);
    }

    #[test]
    fn the_same_seed_gives_the_same_mixed_run() {
        let go = || run(&opts(6), &mix(&[30, 200], &["game"]), 3);
        let (a, b) = (go(), go());
        assert_eq!(a.down_kbps, b.down_kbps);
        assert_eq!(a.sum(|_| true).off.bins, b.sum(|_| true).off.bins);
    }

    /// client/interp.h's carryOn: a steady bend is an arc, and past the horizon it brakes to a stop.
    #[test]
    fn a_car_is_carried_on_round_its_bend_and_then_stops() {
        let (p, v) = carry_on([0.0; 2], [20.0, 0.0], 0.5, 0.2, 0.3, 0.0);
        assert!((p[0] - (0.1f32).sin() * 40.0).abs() < 1e-3 && (p[1] - (1.0 - (0.1f32).cos()) * 40.0).abs() < 1e-3);
        assert!((len(v) - 20.0).abs() < 1e-3);
        let (p, v) = carry_on([0.0; 2], [20.0, 0.0], 0.0, 2.0, 0.3, 0.0);
        assert!((p[0] - (6.0 + 5.0)).abs() < 1e-3 && len(v) == 0.0);
    }

    /// The same numbers as the client's own headers (interp.h, blend.h, jitter.h, built with g++ and called with these).
    #[test]
    fn the_playback_is_the_clients() {
        let near = |a: &[f32], b: &[f32]| assert!(a.iter().zip(b).all(|(x, y)| (x - y).abs() < 2e-3), "{a:?} {b:?}");
        for (vx, vy, rate, dt, h, accel, want) in [
            (20.0, 5.0, 0.5, 0.2, 0.3, 0.0, [4.9434, 3.1982, 19.4009, 6.9717]),
            (20.0, 5.0, -0.8, 0.25, 0.3, -7.0, [5.9202, 2.7184, 19.3928, 0.8728]),
            (3.0, 0.0, 0.2, 0.29, 0.3, -9.0, [1.5827, 2.0169, 1.3339, 0.0775]),
            (15.0, -9.0, 0.4, 0.6, 0.3, 3.0, [9.2022, -2.0181, 6.5932, -2.9477]),
            (25.0, 1.0, 2.9, 0.7, 0.8, 0.0, [12.2038, 13.3069, 0.7709, 25.0081]),
        ] {
            let (p, v) = carry_on([1.0, 2.0], [vx, vy], rate, dt, h, accel);
            near(&[p[0], p[1], v[0], v[1]], &want);
        }
        for (dt, want) in [(0.05, [1.3, 1.9, 6.0, -2.0]), (0.1, [1.575, 1.8083, 4.0, -1.3333]), (0.2, [1.675, 1.775, 0.0, 0.0])] {
            let (p, v) = ped_carry([1.0, 2.0], [6.0, -2.0], dt, 0.15);
            near(&[p[0], p[1], v[0], v[1]], &want);
        }
        near(&[forward_accel([10.0, 0.0], [11.0, 0.5], 0.1)], &[8.0]);
        near(&[bend_pull(0.1, 0.3, 16.0, 100, 300), bend_pull(0.3, 0.3, 16.0, 280, 300), bend_pull(0.3, 0.0, 16.0, 100, 300)], &[8.0, 4.5333, 4.0]);
        let mut b = Blend::default();
        let x: Vec<f32> =
            [0.0, 0.2, 1.4, 1.6, 1.8, 20.0, 20.2].iter().zip(0u64..).map(|(x, k)| b.step([*x, 0.0], [10.0, 0.0], 1000 + k * 20, 200.0, 8.0)[0]).collect();
        near(&x, &[0.0, 0.2, 0.4, 0.7, 1.0, 20.0, 20.2]);
        let late = (0..41).map(|i| i * 37 % 101).collect();
        near(&[delay_target(&late, 33.0, &Play::default())], &[133.0]);
        let mut tl = Timeline::default();
        let mut t = 0;
        for i in 0..22 {
            tl.push(t, Pose::default());
            t += 30 + i * 13 % 17;
        }
        near(&[sender_interval(&tl)], &[43.0]);
    }

    #[test]
    fn play_takes_what_differs_from_the_game() {
        let p: Play = "car_lead=0.5,predict_ms=200".parse().unwrap();
        assert_eq!((p.car_lead, p.predict_ms, p.blend_ms), (0.5, 200, 200.0));
        assert!("car_lead=2".parse::<Play>().is_err() && "nope=1".parse::<Play>().is_err() && "blend_ms".parse::<Play>().is_err());
    }
}
