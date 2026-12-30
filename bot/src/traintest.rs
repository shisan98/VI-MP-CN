//! `--scenario trains [--for <player>]`: do a game's trains go where another player's are (K7), measured from outside with
//! one game. The server needs `vimp_worldsync` on, and this bot has to join before the game: the lowest id leads.
//!
//! "lead" joins first and stays far away. When the player is in, "ear" stands EAR_M west of them and writes down where
//! the game says its trains are, for `--drive` seconds from the first train. Then lead comes to EAR_M east of them and
//! tells that recording as its own, from its start: the game must bring its train back there and keep it on the way.
//! Ear is out of lead's reach, so it goes on hearing the game's own, and each is measured against what lead told for the
//! same moment. Without `--for` a stand-in plays the game (no game needed).

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use crate::scenario;
use vimp_proto::blob::{self, Train};
use vimp_proto::{appearance, Pose, NODE_APPEARANCE};

/// Within the server's 1500 m of the player, and twice it over its 1700 m.
const EAR_M: f32 = 1000.0;
/// After a jump (the start, and each time round) the game puts its train down and catches up.
const SETTLE_MS: u32 = 10_000;

/// The recording at `t` ms from its start: the newest list told by then.
fn at(rec: &[(u32, Vec<Train>)], t: u32) -> &[Train] {
    &rec[rec.partition_point(|r| r.0 <= t).saturating_sub(1)].1
}

/// How far the nearest of `ours` is from each of `told` (m), both for the same moment: the worst; None: one is missing.
fn off(told: &[Train], ours: &[Train]) -> Option<f32> {
    let far = |a: &Train, b: &Train| (0..3).map(|k| (a.pos[k] - b.pos[k]).powi(2)).sum::<f32>().sqrt();
    told.iter().map(|t| ours.iter().map(|o| far(t, o)).min_by(f32::total_cmp)).try_fold(0.0f32, |w, d| Some(w.max(d?)))
}

pub fn run(server: SocketAddr, target: &str, record_s: u64, wait_s: u64, ped: u64) -> i32 {
    let start = Instant::now();
    let say = |m: String| println!("trains: {:.1} s {m}", start.elapsed().as_secs_f32());
    let mut lead = Bot::new("trainlead", server, 0);
    let mut ear: Option<Bot> = None;
    let mut fake: Option<Bot> = None;
    let name = if target.is_empty() { "trainplayer" } else { target };
    let (mut next, mut said, mut hello) = (0u64, 0u64, [false; 3]);
    let mut player: Option<(u16, [f32; 3])> = None;
    let mut rec: Vec<(u32, Vec<Train>)> = Vec::new();
    let mut rec0 = 0u32;
    let mut play0: Option<u32> = None;
    let (mut offs, mut missing, mut fake_told) = (Vec::<f32>::new(), 0u32, None::<Vec<Train>>);
    loop {
        std::thread::sleep(Duration::from_millis(4));
        let now = start.elapsed().as_millis() as u64;
        for b in [Some(&mut lead), ear.as_mut(), fake.as_mut()].into_iter().flatten() {
            b.pump(now);
            if let Some(why) = &b.cl.refused {
                say(format!("FAIL refused: {why}"));
                return 1;
            }
        }
        for (k, b) in [Some(&mut lead), ear.as_mut(), fake.as_mut()].into_iter().enumerate() {
            let Some(b) = b else { continue };
            if let (Some(id), false) = (b.cl.id, hello[k]) {
                hello[k] = true;
                b.cl.set_node(id, NODE_APPEARANCE, appearance(ped, 0));
                b.cl.send_blob(blob::KIND_HELLO_TRAINS, &[]);
                say(format!("{} is in, id {id}", b.cl.name));
            }
        }
        let Some(lead_id) = lead.cl.id else { continue };
        if target.is_empty() && fake.is_none() {
            fake = Some(Bot::new(name, server, 0));
        }
        if player.is_none() {
            if now > wait_s * 1000 {
                say(format!("FAIL no player named {name} in {wait_s} s"));
                return 1;
            }
            player = scenario::find(&lead.cl, name).map(|(id, p)| (id, p.pos));
            if let Some((id, p)) = player {
                say(format!("found {name} (id {id}) at {:.0} {:.0} {:.0}", p[0], p[1], p[2]));
                if id < lead_id {
                    say("FAIL the player was in before this bot: start the bot first".into());
                    return 1;
                }
                ear = Some(Bot::new("trainear", server, 0));
            }
        }
        // Where everybody stands, and what the stand-in's game would say: a train at 15 m/s, or lead's when it follows.
        let tell = now >= next;
        if tell {
            next = now + 250;
        }
        let playing = play0.is_some();
        if let (true, Some(f)) = (tell, fake.as_mut()) {
            if let (Some(id), Some(clock)) = (f.cl.id, f.cl.server_now(now)) {
                f.cl.send_move(id, Pose { pos: [0.0, 0.0, 20.0], ..Pose::default() }, now);
                for (_, b) in f.cl.blobs.drain(..).filter(|b| b.0 == blob::KIND_TRAINS) {
                    fake_told = b.get(2..).and_then(blob::read_trains).map(|r| r.1);
                }
                let own = Train { slot: 0, model: 1, cars: 4, pos: [0.0, now as f32 * 0.015, 20.0], heading: 0.0, speed: 15.0 };
                f.cl.send_blob(blob::KIND_TRAINS, &blob::trains(clock, fake_told.as_deref().unwrap_or(&[own])));
            }
        }
        // Not before the player is found: from far away the server would not say where they are.
        if let (true, Some(clock), Some((_, p))) = (tell, lead.cl.server_now(now), player) {
            let x = if playing { p[0] + EAR_M } else { p[0] + 20_000.0 };
            lead.cl.send_move(lead_id, Pose { pos: [x, p[1], p[2]], ..Pose::default() }, now);
            if let Some(t0) = play0 {
                let len = rec.last().map_or(1, |r| r.0.max(1));
                let t = clock.wrapping_sub(t0) % len;
                lead.cl.send_blob(blob::KIND_TRAINS, &blob::trains(clock, at(&rec, t)));
            }
        }
        let (Some((id, p)), Some(e)) = (player, ear.as_mut()) else { continue };
        if let (true, Some(me)) = (tell, e.cl.id) {
            e.cl.send_move(me, Pose { pos: [p[0] - EAR_M, p[1], p[2]], ..Pose::default() }, now);
        }
        let heard: Vec<_> = e.cl.blobs.drain(..).filter(|b| b.0 == blob::KIND_TRAINS && b.1.get(..2) == Some(&id.to_le_bytes()[..])).collect();
        for (when, list) in heard.iter().filter_map(|b| blob::read_trains(&b.1[2..])) {
            if let Some(t0) = play0 {
                let len = rec.last().map_or(1, |r| r.0.max(1));
                let run = when.wrapping_sub(t0);
                if run > 0x8000_0000 || run % len < SETTLE_MS {
                    continue;
                }
                match off(at(&rec, run % len), &list) {
                    Some(d) => offs.push(d),
                    None => missing += 1,
                }
                if now - said > 5_000 {
                    said = now;
                    let d = off(at(&rec, run % len), &list);
                    say(format!("told {}, the game has {}, off by {d:.1?} m", at(&rec, run % len).len(), list.len()));
                }
            } else if !list.is_empty() || !rec.is_empty() {
                if rec.is_empty() {
                    rec0 = when;
                    say(format!("the game has a train: writing down {record_s} s"));
                }
                rec.push((when.wrapping_sub(rec0), list));
            }
        }
        let recorded = rec.last().map_or(0, |r| r.0);
        if play0.is_none() && u64::from(recorded) >= record_s * 1000 {
            play0 = e.cl.server_now(now);
            let first = &rec[0].1[0];
            say(format!("playing {recorded} ms back from id {lead_id}, from {:.0} {:.0} {:.0}", first.pos[0], first.pos[1], first.pos[2]));
        }
        if rec.is_empty() && now > wait_s * 1000 {
            say(format!("FAIL the game told of no train in {wait_s} s (is vimp_worldsync on?)"));
            return 1;
        }
        // Twice round.
        if let (Some(t0), Some(clock)) = (play0, e.cl.server_now(now)) {
            if clock.wrapping_sub(t0) < 0x8000_0000 && u64::from(clock.wrapping_sub(t0)) >= 2 * u64::from(recorded) {
                break;
            }
        }
    }
    for b in [Some(&mut lead), ear.as_mut(), fake.as_mut()].into_iter().flatten() {
        let bye = b.cl.bye();
        let _ = b.sock.send_to(&bye, server);
    }
    offs.sort_by(f32::total_cmp);
    let q = |p: f32| offs.get(((offs.len() as f32 - 1.0) * p) as usize).copied().unwrap_or(f32::NAN);
    let ok = !offs.is_empty() && q(0.95) < 5.0 && (missing as usize) * 10 < offs.len();
    say(format!("{} looks: off by {:.1} m (half), {:.1} m (95 %), {:.1} m (worst); {missing} looks with a train missing", offs.len(), q(0.5), q(0.95), q(1.0)));
    println!("trains: {}", if ok { "ok" } else { "FAILED" });
    i32::from(!ok)
}
