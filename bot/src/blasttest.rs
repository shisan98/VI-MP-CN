//! `--scenario blast`: a player's explosion throws another and their car (X8), measured with bots over the network, no
//! game.
//!
//! Each round is three bots: one throws a grenade (EXPLOSION, and 200 ms later the HIT its game reads off the copy); one
//! stands by it with a car of its own and does what the client does (client/blast.h, client/boom.h): the car goes when
//! the server says the explosion may harm its player, the player when the HURT comes; one watches both from outside.
//! What is thrown is measured here, not how far the game would throw it.

use std::net::SocketAddr;
use std::time::{Duration, Instant};

use crate::ramtest::Bot;
use vimp_proto::{
    appearance, blob, explosion, motion, read_explosion, read_motion, Pose, ENTITY_VEHICLE, EVENT_EXPLOSION, EXPLOSION_HARMS, MOTION_IDLE,
    MOTION_RAGDOLL, NODE_APPEARANCE, NODE_MOTION,
};

/// As client/blast.h.
const PAIR_MS: u64 = 1_000;
const DOWN_MS: u64 = 1_800;
const HARM_MS: u64 = 200;
const DAMAGE: u16 = 60;
/// How far each is thrown here, in one second.
const THROWN_M: f32 = 5.0;

/// What the watcher saw, in ms from the blast: the car leave, the player go down; and how far from each other's true
/// place both came to rest.
struct Seen {
    car: u64,
    down: u64,
    off: f32,
}

fn round(i: usize, ping: u64, server: SocketAddr, model: u64, ped: u64) -> Result<Seen, String> {
    let start = Instant::now();
    let mut b: Vec<Bot> = ["thrower", "hit", "watcher"].iter().map(|n| Bot::new(&format!("blast{i}{n}"), server, ping / 2)).collect();
    let y = 80_000.0 + 1_000.0 * i as f32;
    let pose = |x: f32, v: f32| Pose { pos: [x, y, 20.0], vel: [v, 0.0, 0.0], ..Pose::default() };
    let (mut said, mut next_pose, mut boom, mut told, mut hit) = (false, 0, None, false, false);
    let (mut car, mut heard, mut hurt): (Option<u16>, Option<u64>, Option<u64>) = (None, None, None);
    let (mut saw_car, mut saw_down, mut up) = (None, None, false);
    loop {
        let now = start.elapsed().as_millis() as u64;
        for x in &mut b {
            x.pump(now);
            if let Some(why) = &x.cl.refused {
                return Err(format!("refused: {why}"));
            }
        }
        if now > 25_000 {
            return Err(format!("took more than 25 s (told {}, hurt {}, seen {:?} {:?})", heard.is_some(), hurt.is_some(), saw_car, saw_down));
        }
        std::thread::sleep(Duration::from_millis(4));
        let Some(ids) = b.iter().map(|x| x.cl.id).collect::<Option<Vec<u16>>>() else { continue };
        if !said {
            said = true;
            for (x, id) in b.iter_mut().zip(&ids) {
                x.cl.set_node(*id, NODE_APPEARANCE, appearance(ped, 0));
                x.cl.set_node(*id, NODE_MOTION, motion(MOTION_IDLE, 0, 0, 0));
                x.cl.send_blob(blob::KIND_HELLO_COMBAT, &[]);
                x.cl.hello_vehicles();
            }
            b[1].cl.claim(1, ENTITY_VEHICLE);
        }
        if car.is_none() {
            car = b[1].cl.mine.get(&1).copied();
            if let Some(c) = car {
                b[1].cl.set_node(c, NODE_APPEARANCE, appearance(model, 0));
            }
        }
        let Some(car) = car else { continue };
        // How far along each is: from its start, 1 s of it.
        let along = |t: Option<u64>| t.map_or(0.0, |t| ((now - t) as f32 / 1000.0).min(1.0));
        let (me, mine) = (along(hurt), along(heard));
        if now >= next_pose {
            next_pose = now + 33;
            let v = |k: f32| if k > 0.0 && k < 1.0 { THROWN_M } else { 0.0 };
            b[0].cl.send_move(ids[0], pose(-10.0, 0.0), now);
            b[1].cl.send_move(ids[1], pose(6.0 + THROWN_M * me, v(me)), now);
            b[1].cl.send_vehicle_move(car, Pose { pos: [4.0 + THROWN_M * mine, y + 6.0, 20.0], ..pose(0.0, v(mine)) }, now);
            b[2].cl.send_move(ids[2], pose(30.0, 0.0), now);
        }
        // The blast, once the watcher has both.
        let ready = b[0].cl.blobs.iter().any(|m| m.0 == blob::KIND_HELLO_COMBAT)
            && b[1].cl.blobs.iter().any(|m| m.0 == blob::KIND_HELLO_COMBAT)
            && b[2].cl.remotes.get(&ids[1]).is_some_and(|r| r.nodes.contains_key(&NODE_MOTION))
            && b[2].cl.remotes.get(&car).is_some_and(|r| r.timeline.last_t().is_some());
        if ready && boom.is_none() {
            boom = Some(now + 1_000);
        }
        let Some(at) = boom.filter(|&t| now >= t) else { continue };
        if !hit && now >= at + HARM_MS {
            hit = true;
            b[0].cl.send_blob(blob::KIND_HIT, &blob::hit(ids[1], DAMAGE, 1));
        }
        if !told {
            told = true;
            b[0].cl.event(ids[0], EVENT_EXPLOSION, explosion([2.0, y, 20.0], 0, 0), now);
        }
        // The one by it.
        if heard.is_none() {
            let flags = b[1].cl.events.iter().filter(|e| e.0 == ids[0] && e.2 == EVENT_EXPLOSION).find_map(|e| read_explosion(&e.3)).map(|e| e.2);
            match flags {
                Some(f) if f & EXPLOSION_HARMS != 0 => heard = Some(now),
                Some(_) => return Err("the server says the explosion may harm no one".into()),
                None => {}
            }
        }
        if hurt.is_none() && b[1].cl.blobs.iter().any(|m| m.0 == blob::KIND_HURT) {
            match heard {
                Some(t) if now - t <= PAIR_MS => hurt = Some(now),
                Some(t) => return Err(format!("the hurt came {} ms after the explosion: not taken for its", now - t)),
                None => return Err("the hurt came before its explosion".into()),
            }
            b[1].cl.set_node(ids[1], NODE_MOTION, motion(MOTION_RAGDOLL, 0, 0, 0));
        }
        if !up && hurt.is_some_and(|t| now >= t + DOWN_MS) {
            up = true;
            b[1].cl.set_node(ids[1], NODE_MOTION, motion(MOTION_IDLE, 0, 0, 0));
        }
        // The watcher.
        let last = |net: u16| b[2].cl.remotes.get(&net).and_then(|r| r.timeline.at(r.timeline.last_t()?)).map(|p| p.pos[0]);
        let down = b[2].cl.remotes.get(&ids[1]).and_then(|r| r.nodes.get(&NODE_MOTION)).and_then(|n| read_motion(&n.1)).map(|m| m.0) == Some(MOTION_RAGDOLL);
        let (Some(px), Some(cx)) = (last(ids[1]), last(car)) else { continue };
        if cx > 4.1 {
            saw_car.get_or_insert(now - at);
        }
        if down {
            saw_down.get_or_insert(now - at);
        }
        if let (true, false, Some(car), Some(down_at)) = (up, down, saw_car, saw_down) {
            if now > hurt.unwrap() + DOWN_MS + 500 {
                for x in &mut b {
                    let bye = x.cl.bye();
                    let _ = x.sock.send_to(&bye, server);
                }
                return Ok(Seen { car, down: down_at, off: (px - 6.0 - THROWN_M).abs().max((cx - 4.0 - THROWN_M).abs()) });
            }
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
        match t.join().unwrap_or_else(|_| Err("the round stopped".into())) {
            Ok(s) => {
                // There and on to the watcher, and a few ticks.
                let ok = s.car < 2 * ping + 250 && s.down < HARM_MS + 2 * ping + 200 && s.off < 0.1;
                bad += i32::from(!ok);
                println!(
                    "blast: ping {ping:>3} ms: a third player saw the car thrown {} ms after the blast and its player {} ms after it; both rest {:.2} m from where they are{}",
                    s.car, s.down, s.off, if ok { "" } else { ": FAILED" }
                );
            }
            Err(e) => {
                bad += 1;
                println!("blast: ping {ping:>3} ms: FAILED: {e}");
            }
        }
    }
    println!("blast: {}", if bad == 0 { "ok".into() } else { format!("{bad} rounds FAILED") });
    i32::from(bad != 0)
}
