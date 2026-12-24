//! `--scenario ride`: a player stands on the bed of a pickup another one drives (F17, X6), measured with bots over the
//! network, no game.
//!
//! Each round is three bots: a driver, a rider who walks 1 m along the bed on the way, and one who watches. For the
//! watcher: how far the rider is from their place on the car, drawn from their poses as any player on foot (as before),
//! and held on the car where NODE_RIDE says.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, read_ride, ride, vehicle, Pose, ENTITY_VEHICLE, F_VEHICLE, NODE_APPEARANCE, NODE_RIDE, NODE_VEHICLE};

/// How far in the past a game draws a player on foot at least (client/jitter.h: minMs), and, when their poses take longer
/// than that, about how much past their coming.
const DRAWN_LATE_MS: u32 = 120;
const POSE_MARGIN_MS: u32 = 40;
const SPEED: f32 = 20.0;
const DRIVE_MS: u64 = 8_000;

fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<(f32, f32, u64), String> {
    let start = Instant::now();
    let ms = || start.elapsed().as_millis() as u64;
    let mut b: Vec<Bot> = ["driver", "rider", "watcher"].iter().map(|n| Bot::new(&format!("ride{i}{n}"), server, ping / 2)).collect();
    let y = 40_000.0 + 1_000.0 * i as f32;
    let mut car = None;
    let (mut drives_at, mut next_pose, mut next_say) = (0, 0, 0);
    let (mut before, mut after, mut off_after) = (0.0f32, 0.0f32, None);
    let mut left_at = None;
    loop {
        let now = ms();
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 25_000 {
            return Err("took more than 25 s".into());
        }
        std::thread::sleep(Duration::from_millis(4));
        let Some(ids) = b.iter().map(|x| x.cl.id).collect::<Option<Vec<u16>>>() else { continue };
        let Some(net) = car else {
            if drives_at == 0 {
                drives_at = 1;
                for (x, id) in b.iter_mut().zip(&ids) {
                    x.cl.set_node(*id, NODE_APPEARANCE, appearance(ped, 0));
                    x.cl.hello_vehicles();
                }
                b[0].cl.claim(1, ENTITY_VEHICLE);
            }
            if let Some(&n) = b[0].cl.mine.get(&1) {
                b[0].cl.set_node(n, NODE_APPEARANCE, appearance(model, 0));
                b[0].cl.set_node(ids[0], NODE_VEHICLE, vehicle(n, -1));
                car = Some(n);
                drives_at = now + 2_000;
            }
            continue;
        };
        // The truth: the car at 20 m/s, and where on it the rider stands: 1 m further along between 3 and 4 s.
        let t = now.saturating_sub(drives_at);
        let drives = now >= drives_at && t < DRIVE_MS;
        let x = SPEED * t.min(DRIVE_MS) as f32 / 1000.0;
        let on = -2.0 + (t as f32 / 1000.0 - 3.0).clamp(0.0, 1.0);
        let v = if drives { SPEED } else { 0.0 };
        if now >= next_pose {
            next_pose = now + 33;
            let at = |x: f32, z: f32, flags: u8| Pose { pos: [x, y, z], vel: [v, 0.0, 0.0], flags, ..Pose::default() };
            b[0].cl.send_vehicle_move(net, at(x, 20.0, F_VEHICLE), now);
            b[0].cl.send_move(ids[0], at(x, 20.0, F_VEHICLE), now);
            b[1].cl.send_move(ids[1], at(x + on, 21.2, 0), now);
            // The watcher rides along in thought: near, so it is told of both.
            b[2].cl.send_move(ids[2], at(x, 20.0, 0), now);
        }
        // As ride.h: from 0.3 s on, five times a second while it walks; off it a second after it stands.
        if now >= next_say && drives && t > 400 {
            next_say = now + 200;
            b[1].cl.set_node(ids[1], NODE_RIDE, ride(net, [on, 0.0, 1.2], 0.0));
        }
        if left_at.is_none() && t > DRIVE_MS + 1_000 && now >= drives_at {
            left_at = Some(now);
            b[1].cl.set_node(ids[1], NODE_RIDE, ride(0, [0.0; 3], 0.0));
        }
        let w = &b[2].cl;
        let says = w.remotes.get(&ids[1]).and_then(|r| r.nodes.get(&NODE_RIDE)).and_then(|n| read_ride(&n.1));
        if let (Some(at), Some((0, ..))) = (left_at, says) {
            off_after = Some(now - at);
        }
        if let (true, 1_500..=7_500, Some(clock)) = (drives, t, w.server_now(now)) {
            let (Some(c), Some(r)) = (w.remotes.get(&net), w.remotes.get(&ids[1])) else { return Err("the watcher does not have them".into()) };
            let last = c.timeline.last_t().and_then(|t| Some((t, c.timeline.at(t)?)));
            let walks = r.timeline.at(clock.wrapping_sub(DRAWN_LATE_MS.max(ping as u32 + POSE_MARGIN_MS)));
            let (Some((lt, lp)), Some(walks)) = (last, walks) else { return Err("the watcher has no poses".into()) };
            let drawn = lp.pos[0] + lp.vel[0] * clock.wrapping_sub(lt) as f32 / 1000.0; // cars are drawn in the present
            before = before.max((walks.pos[0] - (drawn + on)).abs());
            let Some((n, off, _)) = says.filter(|s| s.0 != 0) else { return Err("the watcher was not told it rides".into()) };
            if n != net {
                return Err("it rides something else".into());
            }
            after = after.max((off[0] - on).abs());
        }
        if off_after.is_some() || t > DRIVE_MS + 6_000 {
            break;
        }
    }
    for x in &mut b {
        let bye = x.cl.bye();
        let _ = x.sock.send_to(&bye, server);
    }
    Ok((before, after, off_after.ok_or("the watcher was not told it got off")?))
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
        match t.join().unwrap_or_else(|_| Err("the round stopped".into())) {
            Ok((before, after, off)) => {
                // While it walks at 1 m/s a spot is as old as the way there and the 0.2 s between two of them.
                let ok = after < 0.3 + ping as f32 / 1000.0;
                println!(
                    "ride: ping {ping:>3} ms, at {SPEED:.0} m/s: from its poses the rider was up to {before:.1} m off their place on the car; held on it, {after:.2} m (only while walking on it); off it after {off} ms{}",
                    if ok { "" } else { ": FAILED" }
                );
                bad += i32::from(!ok);
            }
            Err(e) => {
                println!("ride: ping {ping:>3} ms: FAILED: {e}");
                bad += 1;
            }
        }
    }
    println!("ride: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
