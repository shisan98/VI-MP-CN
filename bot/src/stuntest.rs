//! `--scenario stun`: a player's stun gun reaches another (C17), measured with bots over the network, no game.
//!
//! Each round is three bots: one shoots three times, a second apart, and tells each shot as client/stun.h does when it
//! took no health (a HIT of 1 with the stun gun's hash, 250 ms after the shot); one is hit and goes down by the same
//! rules (4 s, once); one watches, and says when it saw them down and up again.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{appearance, blob, motion, read_motion, Pose, MOTION_IDLE, MOTION_RAGDOLL, NODE_APPEARANCE, NODE_MOTION};

/// joaat("weaponspec_special_stungun_default"), the item hash (client/speclists.h).
const STUN_GUN: u64 = joaat(b"weaponspec_special_stungun_default") as u64;
const TELL_MS: u64 = 250;
const LET_GAME_MS: u64 = 150;
const DOWN_MS: u64 = 4_000;
const SPARE_MS: u64 = 3_000;

const fn joaat(s: &[u8]) -> u32 {
    let (mut h, mut i) = (0u32, 0);
    while i < s.len() {
        h = h.wrapping_add(s[i] as u32);
        h = h.wrapping_add(h << 10);
        h ^= h >> 6;
        i += 1;
    }
    h = h.wrapping_add(h << 3);
    h ^= h >> 11;
    h.wrapping_add(h << 15)
}

/// ms from the first shot to the watcher seeing them down, and how long they lay there for it.
fn round(i: usize, ping: u64, server: SocketAddr, ped: u64) -> Result<(u64, u64), String> {
    let start = Instant::now();
    let mut b: Vec<Bot> = ["shooter", "hit", "watcher"].iter().map(|n| Bot::new(&format!("stun{i}{n}"), server, ping / 2)).collect();
    let y = 60_000.0 + 1_000.0 * i as f32;
    let (mut said, mut next_pose, mut first_shot, mut told) = (false, 0, None, 0u64);
    let (mut due, mut down_at, mut spare_to, mut hurts) = (None, None, 0, 0);
    let (mut seen_down, mut seen_up, mut downs, mut was_down) = (None, None, 0, false);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 25_000 {
            return Err(format!("took more than 25 s ({hurts} hurts came)"));
        }
        std::thread::sleep(Duration::from_millis(4));
        let Some(ids) = b.iter().map(|x| x.cl.id).collect::<Option<Vec<u16>>>() else { continue };
        if !said {
            said = true;
            for (x, id) in b.iter_mut().zip(&ids) {
                x.cl.set_node(*id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.set_node(*id, NODE_MOTION, motion(MOTION_IDLE, 0, 0, 0));
                x.cl.send_blob(blob::KIND_HELLO_COMBAT, &[]);
            }
        }
        if now >= next_pose {
            next_pose = now + 50;
            for (k, x) in b.iter_mut().enumerate() {
                x.cl.send_move(ids[k], Pose { pos: [6.0 * k as f32, y, 20.0], ..Pose::default() }, now);
            }
        }
        // The shooter: three shots once everyone is there and the server takes hits.
        let ready = b[0].cl.blobs.iter().any(|m| m.0 == blob::KIND_HELLO_COMBAT)
            && b[1].cl.blobs.iter().any(|m| m.0 == blob::KIND_HELLO_COMBAT)
            && b[2].cl.remotes.get(&ids[1]).is_some_and(|r| r.nodes.contains_key(&NODE_MOTION));
        if ready && first_shot.is_none() {
            first_shot = Some(now + 500);
        }
        let Some(shot) = first_shot else { continue };
        if told < 3 && now >= shot + 1_000 * told + TELL_MS {
            told += 1;
            b[0].cl.send_blob(blob::KIND_HIT, &blob::hit(ids[1], 1, STUN_GUN));
        }
        // The one hit.
        for (kind, body) in std::mem::take(&mut b[1].cl.blobs) {
            if kind != blob::KIND_HURT {
                b[1].cl.blobs.push((kind, body));
                continue;
            }
            hurts += 1;
            if blob::read_hurt(&body) != Some((ids[0], 1, STUN_GUN)) {
                return Err(format!("another hurt came: {body:02x?}"));
            }
            if due.is_none() && down_at.is_none() && now >= spare_to {
                due = Some(now + LET_GAME_MS);
            }
        }
        if due.is_some_and(|t| now >= t) {
            due = None;
            down_at = Some(now);
            b[1].cl.set_node(ids[1], NODE_MOTION, motion(MOTION_RAGDOLL, 0, 0, 0));
        }
        if down_at.is_some_and(|t| now >= t + DOWN_MS) {
            down_at = None;
            spare_to = now + SPARE_MS;
            b[1].cl.set_node(ids[1], NODE_MOTION, motion(MOTION_IDLE, 0, 0, 0));
        }
        // The watcher.
        let state = b[2].cl.remotes.get(&ids[1]).and_then(|r| r.nodes.get(&NODE_MOTION)).and_then(|n| read_motion(&n.1)).map(|m| m.0);
        let is_down = state == Some(MOTION_RAGDOLL);
        if is_down && !was_down {
            downs += 1;
            seen_down.get_or_insert(now);
        }
        if was_down && !is_down {
            seen_up = Some(now);
        }
        was_down = is_down;
        if seen_up.is_some_and(|t| now > t + 500) {
            for x in &mut b {
                let bye = x.cl.bye();
                let _ = x.sock.send_to(&bye, server);
            }
            if (hurts, downs) != (3, 1) {
                return Err(format!("{hurts} of 3 shots came and they went down {downs} times, not once"));
            }
            return Ok((seen_down.unwrap() - shot, seen_up.unwrap() - seen_down.unwrap()));
        }
    }
}

/// Runs the rounds at once; the exit code.
pub fn run(server: SocketAddr, ped: u64) -> i32 {
    let rounds: Vec<_> = [0u64, 40, 100, 200]
        .into_iter()
        .enumerate()
        .map(|(i, ping)| (ping, std::thread::spawn(move || round(i, ping, server, ped))))
        .collect();
    let mut bad = 0;
    for (ping, t) in rounds {
        let r = t.join().unwrap_or_else(|_| Err("the round stopped".into()));
        let ok = matches!(r, Ok((late, lay)) if late < TELL_MS + LET_GAME_MS + 2 * ping + 200 && lay.abs_diff(DOWN_MS) < 250);
        bad += i32::from(!ok);
        match r {
            Ok((late, lay)) => println!(
                "stun: ping {ping:>3} ms: a third player saw them go down {late} ms after the shot, once for three shots, and lie for {lay} ms{}",
                if ok { "" } else { ": FAILED" }
            ),
            Err(e) => println!("stun: ping {ping:>3} ms: FAILED: {e}"),
        }
    }
    println!("stun: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
