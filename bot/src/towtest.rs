//! `--scenario tow`: a trailer goes with the truck that tows it (V13), measured with bots over the network, no game.
//!
//! Each round: one drives a truck with a trailer 8 m behind it at 20 m/s for 4 s, one watches and pushes the trailer on
//! the way (they must not get it), then the driver gets out and the second takes the wheel, asks for the trailer once a
//! second as client/tow.h does, drives on for 2 s and unhooks it.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, blob, read_tow, tow, vehicle, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_APPEARANCE, NODE_TOW, NODE_VEHICLE, TOW_TRAILER};

const SPEED: f32 = 20.0;
const HITCH_M: f32 = 8.0;
const DRIVE_MS: u64 = 4_000;
const AGAIN_MS: u64 = 2_000;

/// What the round gave: how far the trailer was from its place behind the truck in the other's game (m), and how long
/// after taking the wheel the second driver had both (ms).
fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<(f32, u64), String> {
    let start = Instant::now();
    let mut b: Vec<Bot> = ["one", "two", "watcher"].iter().map(|n| Bot::new(&format!("tow{i}{n}"), server, ping / 2)).collect();
    let y = 100_000.0 + 1_000.0 * i as f32;
    let (mut cars, mut claimed, mut next_pose, mut go) = (None, false, 0, 0);
    let (mut pushed, mut out, mut asked, mut has_both, mut next_ask) = (false, false, None, None, 0);
    let (mut off, mut unhooked, mut seen_off) = (0.0f32, None, None);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 30_000 {
            return Err(format!("took more than 30 s (wheel asked {asked:?}, has both {has_both:?}, unhooked {unhooked:?})"));
        }
        std::thread::sleep(Duration::from_millis(4));
        let Some(ids) = b.iter().map(|x| x.cl.id).collect::<Option<Vec<u16>>>() else { continue };
        if !claimed {
            claimed = true;
            for (x, id) in b.iter_mut().zip(&ids) {
                x.cl.set_node(*id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.hello_vehicles();
            }
            b[0].cl.claim(1, ENTITY_VEHICLE);
            b[0].cl.claim(2, ENTITY_VEHICLE);
        }
        let Some((truck, trailer)) = cars else {
            if let (Some(&t), Some(&r)) = (b[0].cl.mine.get(&1), b[0].cl.mine.get(&2)) {
                for n in [t, r] {
                    b[0].cl.set_node(n, NODE_APPEARANCE, appearance(model, 0));
                }
                b[0].cl.set_node(t, NODE_TOW, tow(r, TOW_TRAILER));
                b[0].cl.request_seat(t, -1, true);
                b[0].cl.set_node(ids[0], NODE_VEHICLE, vehicle(t, -1));
                cars = Some((t, r));
                go = now + 2_500;
            }
            continue;
        };
        // Where the truck is: 4 s on, a stop, then 2 s more once the second driver has both.
        let first = now.saturating_sub(go).min(DRIVE_MS);
        let again = has_both.map_or(0, |t: u64| now.saturating_sub(t).min(AGAIN_MS));
        let x = SPEED * (first + again) as f32 / 1000.0;
        let moving = (first > 0 && first < DRIVE_MS) || (again > 0 && again < AGAIN_MS);
        let v = if moving { SPEED } else { 0.0 };
        let mine = |c: &vimp_proto::client::Client, n: u16| c.driving.contains_key(&n) || c.mine.values().any(|m| *m == n);
        if now >= next_pose {
            next_pose = now + 33;
            let at = |x: f32, flags: u8| Pose { pos: [x, y, 20.0], vel: [v, 0.0, 0.0], flags, ..Pose::default() };
            for (k, bot) in b.iter_mut().enumerate() {
                bot.cl.send_move(ids[k], at(x, 0), now);
                for (n, back) in [(truck, 0.0), (trailer, HITCH_M)] {
                    if mine(&bot.cl, n) {
                        bot.cl.send_vehicle_move(n, at(x - back, F_VEHICLE), now);
                    }
                }
            }
        }
        // The second player's car touches the trailer on the way.
        if !pushed && first > 1_000 {
            pushed = true;
            b[1].cl.send_blob(blob::KIND_PUSH, &blob::push(trailer));
        }
        if first > 1_000 && !out && b[1].cl.driving.contains_key(&trailer) {
            return Err("who touched the trailer got it".into());
        }
        // The trailer as the watcher draws it, in the present, against the truck.
        if moving && (first > 1_000 && first < DRIVE_MS - 500 || again > 700 && again < AGAIN_MS - 300) {
            if let Some(clock) = b[2].cl.server_now(now) {
                let drawn = |n: u16| {
                    let t = &b[2].cl.remotes.get(&n)?.timeline;
                    let (at, p) = (t.last_t()?, t.at(t.last_t()?)?);
                    Some(p.pos[0] + p.vel[0] * clock.wrapping_sub(at) as f32 / 1000.0)
                };
                let (Some(t), Some(r)) = (drawn(truck), drawn(trailer)) else { return Err("the watcher does not have both".into()) };
                off = off.max((t - r - HITCH_M).abs());
            }
        }
        let says = |k: usize| b[k].cl.remotes.get(&truck).and_then(|e| e.nodes.get(&NODE_TOW)).and_then(|n| read_tow(&n.1).map(|t| t.0));
        if !out && first == DRIVE_MS && now > go + DRIVE_MS + 500 {
            if says(1) != Some(trailer) || says(2) != Some(trailer) {
                return Err("the others were not told what it tows".into());
            }
            out = true;
            b[0].cl.request_seat(truck, -1, false);
            b[0].cl.set_node(ids[0], NODE_VEHICLE, vehicle(0, 0));
        }
        if out && asked.is_none() && now > go + DRIVE_MS + 1_500 {
            asked = Some(now);
            b[1].cl.request_seat(truck, -1, true);
            b[1].cl.set_node(ids[1], NODE_VEHICLE, vehicle(truck, -1));
        }
        if let (Some(t), None) = (asked, has_both) {
            let has = |n: u16| b[1].cl.driving.contains_key(&n);
            if has(truck) && has(trailer) {
                has_both = Some(now);
            } else if has(truck) && now >= next_ask.max(t) {
                next_ask = now + 1_000;
                b[1].cl.send_blob(blob::KIND_PUSH, &blob::push(trailer));
            }
        }
        if has_both.is_some() && again == AGAIN_MS && unhooked.is_none() {
            unhooked = Some(now);
            b[1].cl.set_node_after(truck, NODE_TOW, tow(0, TOW_TRAILER));
        }
        if unhooked.is_some() && b[2].cl.remotes.get(&truck).and_then(|e| e.nodes.get(&NODE_TOW)).and_then(|n| read_tow(&n.1).map(|t| t.0)) == Some(0) {
            seen_off = Some(now);
        }
        if seen_off.is_some() {
            for x in &mut b {
                let bye = x.cl.bye();
                let _ = x.sock.send_to(&bye, server);
            }
            return Ok((off, has_both.unwrap() - asked.unwrap()));
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, model: u64, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, model, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        let ok = matches!(r, Ok((off, both)) if off < 1.0 && both < 1_500 + 3 * ping);
        bad += i32::from(!ok);
        match r {
            Ok((off, both)) => println!(
                "tow: ping {ping:>3} ms, at {SPEED:.0} m/s: the trailer was at most {off:.2} m off its place behind the truck; one who touched it did not get it; the next driver had truck and trailer {both} ms after asking for the wheel{}",
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("tow: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("tow: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
